/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.TlbPurgePublication

open IA64Branch.ChainEmission
open FullDecodeSpec (Observation aBundle aBundleEncoding templateBits)
open FullDecodeImplementation
open IA64HelperEmitters (Host Declaration)
open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

inductive Kind where
  | cacheLocal | cacheGlobal | cacheGlobalAlat | cacheEntry | regData | regInstruction
  deriving DecidableEq

def format : Kind → FullDecodeSpec.Form
  | .cacheLocal => .mSystem 1 9 (.translation true)
  | .cacheGlobal => .mSystem 1 10 (.translation true)
  | .cacheGlobalAlat => .mSystem 1 11 (.translation true)
  | .cacheEntry => .mSystem 1 52 (.translation true)
  | .regData => .mSystem 1 12 (.translation false)
  | .regInstruction => .mSystem 1 13 (.translation false)

def decode : Kind → Word → Word → Word → BitVec 2 → Observation
  | .cacheLocal => bundlePTC_L
  | .cacheGlobal => bundlePTC_G
  | .cacheGlobalAlat => bundlePTC_GA
  | .cacheEntry => bundlePTC_E
  | .regData => bundlePTR_D
  | .regInstruction => bundlePTR_I

theorem decodeMatches (k : Kind) : FullDecodeSpec.BundleContract
    reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) (decode k) := by
  cases k
  · exact PTC_L_complete
  · exact PTC_G_complete
  · exact PTC_GA_complete
  · exact PTC_E_complete
  · exact PTR_D_complete
  · exact PTR_I_complete

inductive NatState where
  | unknown | clear | set
  deriving DecidableEq

structure Options where
  cpl : Option (BitVec 2)
  nat : Fin 128 → NatState
  pendingExit : Bool

structure Operands where
  sizeRegister : Fin 128
  addressRegister : Fin 128
  release : Bool

def reg (r : BitVec 7) : Fin 128 := ⟨r.toNat, r.isLt⟩

def operands (wire : Observation) : Operands :=
  ⟨reg (wire.extractLsb' 202 7), reg (wire.extractLsb' 194 7), wire.getLsbD 13⟩

inductive Step where
  | localIr (op : Op)
  | brcondTstEqI64 (bank : Nat) (mask : Word) (target : Nat)
  | mb (mask : BitVec 8)
  deriving DecidableEq

structure Emission where
  noReturn : Bool
  exitAfterBundle : Bool
  ir : List Step
  deriving DecidableEq

def privilege (issue : Nat → Helper → List Operation) (site : Nat)
    (x : PrepareInputs) (cpl : Option (BitVec 2)) : List Step :=
  let fault : List Op :=
    [.stI64 (.literal 16) .isr, .movI64 .ip (.literal x.complete.sourceIp)] ++
    (issue site (.raiseException 25 x.complete.sourceIp x.raw (x.slot.zeroExtend 32))).map .generic
  let ops : List Op := match cpl with
    | some 0 => []
    | some _ => fault
    | none => [.andI64 (.guard site) .psr (.literal 0x300000000),
               .brcondI64 false (.guard site) 0 site] ++ fault ++ [.setLabel site]
  ops.map .localIr

def natGuard (issue : Nat → Helper → List Operation) (site : Nat) (x : PrepareInputs)
    (r : Fin 128) (state : NatState) : List Step :=
  let fault : List Step := .localIr (.movI64 .ip (.literal x.complete.sourceIp)) ::
    (issue site (.raiseNaT 0 (x.complete.sourceIp ||| x.slot.zeroExtend 64))).map
      (fun op => Step.localIr (.generic op))
  if r = 0 then [] else
    match state with
    | .clear => []
    | .set => fault
    | .unknown =>
      [.brcondTstEqI64 (r.val / 64) ((1 : Word) <<< BitVec.ofNat 64 (r.val % 64)) site] ++
      fault ++ [.localIr (.setLabel site)]

def translationReg (k : Kind) : Bool := k = .regData || k = .regInstruction

def suboperation : Kind → BitVec 32
  | .cacheLocal | .regInstruction => 0
  | .cacheGlobal | .regData => 1
  | .cacheEntry => 2
  | .cacheGlobalAlat => 3

def declaration (k : Kind) : Declaration :=
  ⟨if translationReg k then "ptr_purge" else "ptc_purge", .noResult,
    [.env, .i64, .i64, .i32, .i64, .i32], 0⟩

def wrapper (host : Host) (k : Kind) : IA64HelperEmitters.Wrapper :=
  if translationReg k then IA64HelperEmitters.compiled_ptr_purge host
  else IA64HelperEmitters.compiled_ptc_purge host

def sourceValue (r : Fin 128) : Ref := if r = 0 then .i64 0 else .gr r

def args (k : Kind) (o : Operands) (x : PrepareInputs) : List Operand :=
  [⟨.ptr, .env⟩, ⟨.i64, sourceValue o.addressRegister⟩,
    ⟨.i64, if k = .cacheEntry then .i64 0 else sourceValue o.sizeRegister⟩,
    ⟨.i32, .i32 (suboperation k)⟩, ⟨.i64, .i64 x.raw⟩,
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
  cases host <;> cases k <;> simp only [cCall, IA64GenericTail.callPublication] <;> rfl

def cReleaseCode (release : Bool) : List Step :=
  if release then [.mb (0x20 ||| 0x04 ||| 0x08)] else []

def releaseCode (release : Bool) : List Step :=
  if release then [.mb 0x2c] else []

theorem releaseMatches (release : Bool) : cReleaseCode release = releaseCode release := by
  cases release <;> rfl

def body (issue : Nat → Helper → List Operation) (invoke : List Operation)
    (barrier : Bool → List Step) (site : Nat)
    (k : Kind) (o : Operands) (x : PrepareInputs) (options : Options) : List Step :=
  let address := natGuard issue (16 * site + 11) x o.addressRegister (options.nat o.addressRegister)
  let size := if k = .cacheEntry then [] else
    natGuard issue (16 * site + 12) x o.sizeRegister (options.nat o.sizeRegister)
  let sync : List Op := [.movI64 .ip (.literal (x.complete.sourceIp &&& 0xfffffffffffffff0#64)),
                        .stI32 (x.slot.zeroExtend 32) .faultSlot]
  privilege issue (16 * site + 10) x options.cpl ++ address ++ size ++ sync.map .localIr ++
    barrier (!translationReg k && o.release) ++ invoke.map (fun ir => .localIr (.generic ir))

def assemble (options : Options) (x : SelectedInputs) (pre post : List Op)
    (issue : List Step) : Emission :=
  let qp := x.prepare.qp
  let dead := x.prepare.knownZero.getLsbD qp.val
  let skip := qp.val != 0 && !x.prepare.knownOne.getLsbD qp.val
  let before : List Step := if skip then [.localIr (.brcondI64 false (.pr qp) 0 6)] else []
  let after : List Step := if skip then [.localIr (.setLabel 6)] else []
  ⟨x.prepare.complete.trackSuppression, options.pendingExit || !dead,
    pre.map .localIr ++ (if dead then [] else before ++ issue ++ after) ++ post.map .localIr⟩

def cEmit (host : Host) (abi : Abi) (site : Nat) (k : Kind) (o : Operands)
    (options : Options) (x : SelectedInputs) : Emission :=
  assemble options x (cPrefix host abi site x)
    (cSuccess host abi (16 * site + 3) x.prepare.complete ++ cFallthrough host abi site x)
    (body (cEmitHelper host abi) (cCall host abi (16 * site + 9) k o x.prepare) cReleaseCode site k o x.prepare options)

def emit (abi : Abi) (site : Nat) (k : Kind) (o : Operands)
    (options : Options) (x : SelectedInputs) : Emission :=
  assemble options x (prefixIR abi site x)
    (success abi (16 * site + 3) x.prepare.complete ++ fallthrough abi site x)
    (body (emitHelper abi) (call abi (16 * site + 9) k o x.prepare) releaseCode site k o x.prepare options)

theorem emitMatches (host : Host) (abi : Abi) (site : Nat) (k : Kind) (o : Operands)
    (options : Options) (x : SelectedInputs) :
    cEmit host abi site k o options x = emit abi site k o options x := by
  have helper : cEmitHelper host abi = emitHelper abi :=
    funext fun point => funext (helperPublication host abi point)
  simp only [cEmit, emit, helper, callMatches, prefixPublication,
    successPublication, fallthroughPublication, funext releaseMatches]

def legal (k : Kind) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) low high index

def cSlot (host : Host) (abi : Abi) (site : Nat) (k : Kind) (options : Options)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2) : Option Emission :=
  let wire := decode k low high ip index
  if wire.getLsbD 394 then
    let pc := prepareObservation x.prepare wire index .short
    some (cEmit host abi site k (operands wire) options
      {x with prepare := pc, stop := cStop ((cTemplate low).setWidth 5) index})
  else none

def slot (abi : Abi) (site : Nat) (k : Kind) (options : Options) (x : SelectedInputs)
    (low high ip : Word) (index : BitVec 2) : Emission :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) low high ip index
  let pc := prepareObservation x.prepare wire index .short
  emit abi site k (operands wire) options
    {x with prepare := pc, stop := IA64Branch.B1.sdmStop (templateBits low) index}

def Contract (k : Kind) : Prop :=
  ∀ (host : Host) (abi : Abi) (site : Nat) (options : Options) (x : SelectedInputs)
    (low high ip : Word) (index : BitVec 2), legal k low high index →
    cSlot host abi site k options x low high ip index = some (slot abi site k options x low high ip index)

theorem publication (k : Kind) : Contract k := by
  intro host abi site options x low high ip index assigned
  obtain ⟨decoded, selected⟩ := decodeMatches k low high ip index
  unfold cSlot
  rw [if_pos (selected.mpr assigned)]
  simp only [slot, shortStop low index assigned.1, decoded, emitMatches]

theorem cacheLocalPublication : Contract .cacheLocal := publication _
theorem cacheGlobalPublication : Contract .cacheGlobal := publication _
theorem cacheGlobalAlatPublication : Contract .cacheGlobalAlat := publication _
theorem cacheEntryPublication : Contract .cacheEntry := publication _
theorem regDataPublication : Contract .regData := publication _
theorem regInstructionPublication : Contract .regInstruction := publication _

end IA64Branch.TlbPurgePublication
