/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.FpStatusPublication

open IA64Branch.ChainEmission
open FullDecodeSpec (Observation aBundle aBundleEncoding templateBits)
open FullDecodeImplementation
open IA64HelperEmitters (Host Declaration)
open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

inductive Kind where
  | setControls | clearFlags | checkFlags
  deriving DecidableEq

def form : Kind → FullDecodeSpec.Form
  | .setControls => .fStatus 4
  | .clearFlags => .fStatus 5
  | .checkFlags => .fStatus 8

def declaration : Kind → Declaration
  | .setControls => ⟨"fsetc", .noResult, [.env, .i32, .i32, .i32], 0⟩
  | .clearFlags => ⟨"fclrf", .noResult, [.env, .i32], 1⟩
  | .checkFlags => ⟨"fchkf", .i64, [.env, .i32], 1⟩

def wrapper (host : Host) : Kind → IA64HelperEmitters.Wrapper
  | .setControls => IA64HelperEmitters.compiled_fsetc host
  | .clearFlags => IA64HelperEmitters.compiled_fclrf host
  | .checkFlags => IA64HelperEmitters.compiled_fchkf host

structure Operands where
  sf : BitVec 32
  andMask : BitVec 32
  orMask : BitVec 32
  deriving DecidableEq

def cOperands (wire : Observation) : Operands :=
  ⟨(wire.extractLsb' 186 8).zeroExtend 32, (wire.extractLsb' 202 8).zeroExtend 32,
    (wire.extractLsb' 194 8).zeroExtend 32⟩

def args (k : Kind) (o : Operands) : List Operand :=
  [⟨.ptr, .env⟩, ⟨.i32, .i32 o.sf⟩] ++
    if k = .setControls then [⟨.i32, .i32 o.andMask⟩, ⟨.i32, .i32 o.orMask⟩] else []

def outputs (k : Kind) (site : Nat) : List Operand :=
  if k = .checkFlags then [⟨.i64, .branchDecision site⟩] else []

def cCall (host : Host) (abi : Abi) (site : Nat) (k : Kind) (o : Operands) :
    List Operation :=
  let actual := wrapper host k
  let operands := outputs k site ++ args k o
  let typed (argument : IA64HelperEmitters.Operand) : Operand :=
    ⟨argument.conversion, (operands[argument.parameter]?.getD ⟨.ptr, .env⟩).ref⟩
  cAppendCall abi site (actual.result.map typed).toList (actual.inputs.map typed) actual.metadata

def callIR (abi : Abi) (site : Nat) (k : Kind) (o : Operands) : List Operation :=
  appendCall abi site (outputs k site) (args k o) (IA64HelperEmitters.expectedMetadata (declaration k))

theorem callMatches (host : Host) (abi : Abi) (site : Nat) (k : Kind) (o : Operands) :
    cCall host abi site k o = callIR abi site k o := by
  cases host <;> cases k <;> simp only [cCall, IA64GenericTail.callPublication] <;> rfl

def caller (k : Kind) (site : Nat) (x : PrepareInputs) (call recovery : List Op) : List Op :=
  match k with
  | .setControls => [.movI64 .ip (.literal (x.complete.sourceIp &&& 0xfffffffffffffff0#64)),
                     .stI32 (x.slot.zeroExtend 32) .faultSlot] ++ call
  | .clearFlags => call
  | .checkFlags =>
    let done := 16 * site + 10
    call ++ [.brcondI64 false (.branchDecision (16 * site + 9)) 0 done] ++
      recovery ++ [.setLabel done]

def assemble (k : Kind) (site : Nat) (x : SelectedInputs)
    (pre done call : List Op) (recover : CompleteInputs → CompleteResult) : CompleteResult :=
  let p := x.prepare
  let c := p.complete
  let dead := p.knownZero.getLsbD p.qp.val
  let skip := p.qp.val != 0 && !p.knownOne.getLsbD p.qp.val
  let taken := recover {(enter p).complete with hasSkip := skip}
  let before := if skip then [.brcondI64 false (.pr p.qp) 0 6] else []
  let after := if skip then [.setLabel 6] else []
  let body := if dead then [] else before ++ caller k site p call taken.exit.code ++ after
  let allocated := if !dead && k = .checkFlags then taken.exit.allocated else c.chaining.allocated.val
  ⟨c.trackSuppression, ⟨allocated, pre ++ body ++ done⟩⟩

def cEmit (host : Host) (abi : Abi) (site : Nat) (k : Kind) (o : Operands)
    (x : SelectedInputs) : CompleteResult :=
  let n := 16 * site + 9
  let call := (cCall host abi n k o).map GenericIR.generic
  assemble k site x (cPrefix host abi site x)
    (cSuccess host abi (16 * site + 3) x.prepare.complete ++ cFallthrough host abi site x)
    call (cCompleteDirect host abi site)

def emit (abi : Abi) (site : Nat) (k : Kind) (o : Operands) (x : SelectedInputs) :
    CompleteResult :=
  let n := 16 * site + 9
  let call := (callIR abi n k o).map GenericIR.generic
  assemble k site x (prefixIR abi site x)
    (success abi (16 * site + 3) x.prepare.complete ++ fallthrough abi site x)
    call (completeDirect abi site)

theorem emitMatches (host : Host) (abi : Abi) (site : Nat) (k : Kind) (o : Operands)
    (x : SelectedInputs) : cEmit host abi site k o x = emit abi site k o x := by
  simp only [cEmit, emit, callMatches, prefixPublication,
    successPublication, fallthroughPublication, funext (directGeneratorPublication host abi site)]

def cBundle : Kind → Word → Word → Word → BitVec 2 → Observation
  | .setControls => bundleFSETC
  | .clearFlags => bundleFCLRF
  | .checkFlags => bundleFCHKF

def expectedBundle (k : Kind) :=
  aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (form k)

def legal (k : Kind) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (form k) low high index

theorem bundleMatches (k : Kind) (low high ip : Word) (index : BitVec 2) :
    cBundle k low high ip index = expectedBundle k low high ip index ∧
    ((cBundle k low high ip index).getLsbD 394 = true ↔ legal k low high index) := by
  cases k
  · exact FSETC_complete _ _ _ _
  · exact FCLRF_complete _ _ _ _
  · exact FCHKF_complete _ _ _ _

def cSlot (host : Host) (abi : Abi) (site : Nat) (k : Kind) (x : SelectedInputs)
    (low high ip : Word) (index : BitVec 2) : Option CompleteResult :=
  let wire := cBundle k low high ip index
  if wire.getLsbD 394 then
    let pc := prepareObservation x.prepare wire index .short
    some (cEmit host abi site k (cOperands wire)
      {x with prepare := pc, stop := cStop ((cTemplate low).setWidth 5) index})
  else none

def slot (abi : Abi) (site : Nat) (k : Kind) (x : SelectedInputs)
    (low high ip : Word) (index : BitVec 2) : CompleteResult :=
  let wire := expectedBundle k low high ip index
  let pc := prepareObservation x.prepare wire index .short
  emit abi site k (cOperands wire) {x with prepare := pc, stop := IA64Branch.B1.sdmStop (templateBits low) index}

def Contract (k : Kind) : Prop :=
  ∀ (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs)
    (low high ip : Word) (index : BitVec 2), legal k low high index →
    cSlot host abi site k x low high ip index = some (slot abi site k x low high ip index)

theorem publication (k : Kind) : Contract k := by
  intro host abi site x low high ip index assigned
  obtain ⟨decoded, selected⟩ := bundleMatches k low high ip index
  unfold cSlot
  rw [if_pos (selected.mpr assigned)]
  simp only [slot, shortStop low index assigned.1, decoded, emitMatches]

theorem setControlPublication : Contract .setControls := publication _
theorem clearFlagsPublication : Contract .clearFlags := publication _
theorem checkFlagsPublication : Contract .checkFlags := publication _

end IA64Branch.FpStatusPublication
