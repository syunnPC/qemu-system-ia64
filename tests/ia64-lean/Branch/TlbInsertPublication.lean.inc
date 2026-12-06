/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.TlbInsertPublication

open IA64Branch.ChainEmission
open IA64Branch.TlbPurgePublication (Step Emission NatState Options)
open FullDecodeSpec (Observation aBundle aBundleEncoding templateBits)
open FullDecodeImplementation
open IA64HelperEmitters (Host Declaration Metadata)
open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

inductive Kind where
  | cache (instruction : Bool)
  | reg (instruction : Bool)
  deriving DecidableEq

def format : Kind → FullDecodeSpec.Form
  | .cache false => .mSystem 1 46 (.translation false)
  | .cache true => .mSystem 1 47 (.translation false)
  | .reg false => .mSystem 1 14 (.translation false)
  | .reg true => .mSystem 1 15 (.translation false)

def decode : Kind → Word → Word → Word → BitVec 2 → Observation
  | .cache false => bundleITC_D
  | .cache true => bundleITC_I
  | .reg false => bundleITR_D
  | .reg true => bundleITR_I

theorem decodeMatches (k : Kind) : FullDecodeSpec.BundleContract
    reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) (decode k) := by
  cases k with
  | cache i =>
    cases i
    · exact ITC_D_complete
    · exact ITC_I_complete
  | reg i =>
    cases i
    · exact ITR_D_complete
    · exact ITR_I_complete

def setsSlotExit : Kind → Bool
  | .cache i | .reg i => i

def writesTr : Kind → Bool
  | .reg _ => true
  | .cache _ => false

structure Config where
  common : Options
  extractsLowByte : Bool
  itrCount : BitVec 32
  dtrCount : BitVec 32

structure Operands where
  src : Fin 128
  idx : Fin 128

def operands (wire : Observation) : Operands :=
  let r := IA64Branch.TlbPurgePublication.reg
  ⟨r (wire.extractLsb' 202 7), r (wire.extractLsb' 194 7)⟩

def declaration (k : Kind) : Declaration :=
  if writesTr k then ⟨"itr_insert", .noResult, [.env, .i64, .i64, .i32, .i64, .i32], 0⟩
  else ⟨"itc_insert", .noResult, [.env, .i64, .i32, .i64, .i32], 0⟩

def wrapper (host : Host) (k : Kind) : IA64HelperEmitters.Wrapper :=
  if writesTr k then IA64HelperEmitters.compiled_itr_insert host
  else IA64HelperEmitters.compiled_itc_insert host

def args (k : Kind) (o : Operands) (x : PrepareInputs) : List Operand :=
  let gr := IA64Branch.TlbPurgePublication.sourceValue
  [⟨.ptr, .env⟩, ⟨.i64, gr o.src⟩] ++
    (if writesTr k then [⟨.i64, gr o.idx⟩] else []) ++
    [⟨.i32, .i32 (if setsSlotExit k then 0 else 1)⟩, ⟨.i64, .i64 x.raw⟩,
      ⟨.i32, .i32 (x.slot.zeroExtend 32)⟩]

def cCall (host : Host) (abi : Abi) (site : Nat) (k : Kind)
    (o : Operands) (x : PrepareInputs) : List Operation :=
  let w := wrapper host k
  let actual (p : IA64HelperEmitters.Operand) : Operand :=
    ⟨p.conversion, ((args k o x)[p.parameter]?.getD ⟨.ptr, .env⟩).ref⟩
  cAppendCall abi site (w.result.map actual).toList (w.inputs.map actual) w.metadata

def call (abi : Abi) (site : Nat) (k : Kind) (o : Operands) (x : PrepareInputs) :
    List Operation :=
  appendCall abi site [] (args k o x) (IA64HelperEmitters.expectedMetadata (declaration k))

theorem callMatches (host : Host) (abi : Abi) (site : Nat) (k : Kind)
    (o : Operands) (x : PrepareInputs) : cCall host abi site k o x = call abi site k o x := by
  cases host <;> cases k <;> rename_i i <;> cases i <;>
    simp only [cCall, IA64GenericTail.callPublication] <;> rfl

def fault (issue : Nat → Helper → List Operation) (site : Nat)
    (code : BitVec 32) (isr : Option Word) (x : PrepareInputs) : List Step :=
  let words : List Op := isr.toList.map (fun v => GenericIR.stI64 (.literal v) .isr) ++
    [GenericIR.movI64 .ip (.literal x.complete.sourceIp)]
  let call := (issue site (.raiseException code x.complete.sourceIp x.raw
    (x.slot.zeroExtend 32))).map GenericIR.generic
  (words ++ call).map .localIr

def icGuard (issue : Nat → Helper → List Operation) (site : Nat) (x : PrepareInputs) :
    List Step :=
  [.localIr (.andI64 (.guard site) .psr (.literal 8192)),
   .localIr (.brcondI64 false (.guard site) 0 site)] ++
    fault issue site 2 (some 0) x ++ [.localIr (.setLabel site)]

def indexValue (r : Fin 128) : TcgValue Nat := if r = 0 then .literal 0 else .gr r

def indexGuard (issue : Nat → Helper → List Operation) (site : Nat) (x : PrepareInputs)
    (options : Config) (k : Kind) (o : Operands) : List Step :=
  let n := (if setsSlotExit k then options.itrCount else options.dtrCount).zeroExtend 64
  let low : Op := if options.extractsLowByte then .extractI64 (.guard site) (indexValue o.idx) 0 8
    else .andI64 (.guard site) (indexValue o.idx) (.literal 255)
  [Step.localIr low, .localIr (.brcondLtuI64 (.guard site) n site)] ++
    fault issue site 27 (some 0x30) x ++ [.localIr (.setLabel site)]

def cLeave (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs) : List Op :=
  let c := x.prepare.complete
  let last := x.prepare.slot ≥ 2
  let ip := if last then c.sourceIp + 16 else c.sourceIp
  let slot := if last then 0 else x.prepare.slot + 1
  let slots := (slot.zeroExtend 32 &&& 3) ||| ((c.completionSlot.zeroExtend 32 &&& 3) <<< 2)
  let native := if c.nativeDynamic || c.singleStep ||
      !(if c.virtual then x.nextVaImplemented else x.nextPaImplemented) then
    (cEmitNativeRefs host abi (16 * site + 15) (.i64 ip) .cpuPsr c.sourceIp slots 0 0).map .generic
    else []
  let faultSlot :=
    if last then cExitPrefix c.extract x.stop none ip
    else [.st8I32 (if x.stop then 1 else 0) .groupStart,
          .stI32 (slot.zeroExtend 32) .faultSlot] ++ cSetRi none slot ++ [.movI64 .ip (.literal ip)]
  cSuccess host abi (16 * site + 3) c ++ native ++ faultSlot ++ cExit0.map .generic

def leave (abi : Abi) (site : Nat) (x : SelectedInputs) : List Op :=
  let c := x.prepare.complete
  let last := x.prepare.slot ≥ 2
  let ip := if last then c.sourceIp + 16 else c.sourceIp
  let slot := if last then 0 else x.prepare.slot + 1
  let slots := (slot.zeroExtend 32 &&& 3) ||| ((c.completionSlot.zeroExtend 32 &&& 3) <<< 2)
  let native := if c.nativeDynamic || c.singleStep ||
      !(if c.virtual then x.nextVaImplemented else x.nextPaImplemented) then
    (emitNativeRefs abi (16 * site + 15) (.i64 ip) .cpuPsr c.sourceIp slots 0 0).map .generic
    else []
  let faultSlot :=
    if last then exitPrefix c.extract x.stop none ip
    else [.st8I32 (if x.stop then 1 else 0) .groupStart,
          .stI32 (slot.zeroExtend 32) .faultSlot] ++ setRi none slot ++ [.movI64 .ip (.literal ip)]
  success abi (16 * site + 3) c ++ native ++ faultSlot ++ [.generic (.exitTb 0)]

theorem leaveMatches (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs) :
    cLeave host abi site x = leave abi site x := by
  simp only [cLeave, leave, successPublication, nativeRefsPublication, setRiPublication,
    SystemTerminal.terminalExitPrefix, cExit0, List.map_cons, List.map_nil]

def body (issue : Nat → Helper → List Operation) (invoke : List Operation) (site : Nat)
    (k : Kind) (o : Operands) (x : PrepareInputs) (options : Config) : List Step :=
  let nat := IA64Branch.TlbPurgePublication.natGuard
  let issueChecks := if writesTr k then
      nat issue (16 * site + 13) x o.idx (options.common.nat o.idx) ++
      indexGuard issue (16 * site + 14) x options k o
    else []
  icGuard issue (16 * site + 10) x ++
    IA64Branch.TlbPurgePublication.privilege issue (16 * site + 11) x options.common.cpl ++
    nat issue (16 * site + 12) x o.src (options.common.nat o.src) ++ issueChecks ++
    [.localIr (.movI64 .ip (.literal (x.complete.sourceIp &&& 0xfffffffffffffff0#64))),
     .localIr (.stI32 (x.slot.zeroExtend 32) .faultSlot)] ++
    invoke.map (fun op => Step.localIr (.generic op))

def assemble (k : Kind) (options : Config) (x : SelectedInputs)
    (pre post terminal : List Op) (issue admissionFault : List Step) : Emission :=
  let p := x.prepare
  let dead := p.knownZero.getLsbD p.qp.val
  let skip := p.qp.val != 0 && !p.knownOne.getLsbD p.qp.val
  let misplaced := !writesTr k && !x.stop
  let exits := misplaced || setsSlotExit k
  let before : List Step := if skip then [.localIr (.brcondI64 false (.pr p.qp) 0 6)] else []
  let after : List Step := if skip then [.localIr (.setLabel 6)] else []
  let code := if dead then [] else before ++
    (if misplaced then admissionFault else issue ++ (if setsSlotExit k then terminal.map .localIr else [])) ++ after
  let stops := !dead && exits && !skip
  ⟨stops || p.complete.trackSuppression, options.common.pendingExit || (!dead && !exits),
    pre.map .localIr ++ code ++ (if stops then [] else post.map .localIr)⟩

def cEmit (host : Host) (abi : Abi) (site : Nat) (k : Kind) (o : Operands)
    (options : Config) (x : SelectedInputs) : Emission :=
  let exception := cEmitHelper host abi
  assemble k options x (cPrefix host abi site x)
    (cSuccess host abi (16 * site + 3) x.prepare.complete ++ cFallthrough host abi site x)
    (cLeave host abi site x)
    (body exception (cCall host abi (16 * site + 9) k o x.prepare) site k o x.prepare options)
    (fault exception (16 * site + 8) 2 none x.prepare)

def emit (abi : Abi) (site : Nat) (k : Kind) (o : Operands)
    (options : Config) (x : SelectedInputs) : Emission :=
  let exception := emitHelper abi
  assemble k options x (prefixIR abi site x)
    (success abi (16 * site + 3) x.prepare.complete ++ fallthrough abi site x)
    (leave abi site x)
    (body exception (call abi (16 * site + 9) k o x.prepare) site k o x.prepare options)
    (fault exception (16 * site + 8) 2 none x.prepare)

theorem emitMatches (host : Host) (abi : Abi) (site : Nat) (k : Kind) (o : Operands)
    (options : Config) (x : SelectedInputs) : cEmit host abi site k o options x = emit abi site k o options x := by
  have helper : cEmitHelper host abi = emitHelper abi :=
    funext fun point => funext (helperPublication host abi point)
  simp only [cEmit, emit, helper, callMatches, prefixPublication,
    successPublication, fallthroughPublication, leaveMatches]

def legal (k : Kind) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) low high index

def cSlot (host : Host) (abi : Abi) (site : Nat) (k : Kind) (options : Config)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2) : Option Emission :=
  let wire := decode k low high ip index
  if wire.getLsbD 394 then
    let pc := prepareObservation x.prepare wire index .short
    some (cEmit host abi site k (operands wire) options
      {x with prepare := pc, stop := cStop ((cTemplate low).setWidth 5) index})
  else none

def slot (abi : Abi) (site : Nat) (k : Kind) (options : Config) (x : SelectedInputs)
    (low high ip : Word) (index : BitVec 2) : Emission :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) low high ip index
  let pc := prepareObservation x.prepare wire index .short
  emit abi site k (operands wire) options
    {x with prepare := pc, stop := IA64Branch.B1.sdmStop (templateBits low) index}

def Contract (k : Kind) : Prop :=
  ∀ (host : Host) (abi : Abi) (site : Nat) (options : Config) (x : SelectedInputs)
    (low high ip : Word) (index : BitVec 2), legal k low high index →
    cSlot host abi site k options x low high ip index = some (slot abi site k options x low high ip index)

theorem publication (k : Kind) : Contract k := by
  intro host abi site options x low high ip index assigned
  obtain ⟨decoded, selected⟩ := decodeMatches k low high ip index
  unfold cSlot
  rw [if_pos (selected.mpr assigned)]
  simp only [slot, shortStop low index assigned.1, decoded, emitMatches]

theorem cacheDataPublication : Contract (.cache false) := publication _
theorem cacheInstructionPublication : Contract (.cache true) := publication _
theorem regDataPublication : Contract (.reg false) := publication _
theorem regInstructionPublication : Contract (.reg true) := publication _

end IA64Branch.TlbInsertPublication
