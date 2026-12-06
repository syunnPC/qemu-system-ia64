/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission.SystemTerminal

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word
open FullDecodeSpec (Form Observation BundleContract aBundle aBundleEncoding templateBits)
open FullDecodeImplementation

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

inductive Kind where
  | bank (one : Bool) | clear (predicatesOnly : Bool) | epc | rfi
  deriving DecidableEq

structure Options where
  cpl : Option (BitVec 2)
  virtualization : Bool

def format : Kind → Form
  | .bank false => .branch (.system 12)
  | .bank true => .branch (.system 13)
  | .clear false => .branch (.system 4)
  | .clear true => .branch (.system 5)
  | .epc => .branch (.system 16)
  | .rfi => .branch (.system 8)

def decode : Kind → Word → Word → Word → BitVec 2 → Observation
  | .bank false => bundleBSW0
  | .bank true => bundleBSW1
  | .clear false => bundleCLRRRB
  | .clear true => bundleCLRRRB_PR
  | .epc => bundleEPC
  | .rfi => bundleRFI

theorem decoded (kind : Kind) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) (decode kind) := by
  cases kind with
  | bank one => cases one
                · exact BSW0_complete
                · exact BSW1_complete
  | clear pr => cases pr
                · exact CLRRRB_complete
                · exact CLRRRB_PR_complete
  | epc => exact EPC_complete
  | rfi => exact RFI_complete

def helperInputs (kind : Kind) (ip raw : Word) (slot : BitVec 8) : List Ref :=
  match kind with
  | .bank one | .clear one => [Ref.env, .i32 (if one then 1 else 0)]
  | .epc => [.env, .i64 ip, .i64 raw, .i32 (slot.zeroExtend 32)]
  | .rfi => [.env, .i64 ip, .i32 (slot.zeroExtend 32)]

def cHelper (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : Kind)
    (ip raw : Word) (slot : BitVec 8) : List Operation :=
  let wrapper := match kind with
    | .bank _ => IA64HelperEmitters.compiled_set_psr_bn host
    | .clear _ => IA64HelperEmitters.compiled_clrrrb_rse host
    | .epc => IA64HelperEmitters.compiled_epc host
    | .rfi => IA64HelperEmitters.compiled_rfi host
  let args := helperInputs kind ip raw slot
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (args[field.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map operand).toList (wrapper.inputs.map operand) wrapper.metadata

def helper (abi : Abi) (site : Nat) (kind : Kind) (ip raw : Word) (slot : BitVec 8) : List Operation :=
  match kind with
  | .bank one =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i32, .i32 (if one then 1 else 0)⟩]
      ⟨"helper_info_set_psr_bn", "helper_set_psr_bn", "void (CPUArchState *, uint32_t)", "set_psr_bn", 176, 0⟩
  | .clear pr =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i32, .i32 (if pr then 1 else 0)⟩]
      ⟨"helper_info_clrrrb_rse", "helper_clrrrb_rse", "void (CPUArchState *, uint32_t)", "clrrrb_rse", 176, 0⟩
  | .epc =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, .i64 ip⟩, ⟨.i64, .i64 raw⟩, ⟨.i32, .i32 (slot.zeroExtend 32)⟩]
      ⟨"helper_info_epc", "helper_epc", "void (CPUArchState *, uint64_t, uint64_t, uint32_t)", "epc", 10544, 0⟩
  | .rfi =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, .i64 ip⟩, ⟨.i32, .i32 (slot.zeroExtend 32)⟩]
      ⟨"helper_info_rfi", "helper_rfi", "void (CPUArchState *, uint64_t, uint32_t)", "rfi", 1328, 0⟩

theorem helperCall (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : Kind)
    (ip raw : Word) (slot : BitVec 8) : cHelper host abi site kind ip raw slot = helper abi site kind ip raw slot := by
  cases host <;> cases kind <;> simp only [cHelper, callPublication] <;> rfl

def issue (helperCall : Nat → Helper → List Operation) (site : Nat)
    (code : BitVec 32) (ip raw : Word) (slot : BitVec 8) : List Op :=
  moveIR .ip (.literal ip) ++
    (helperCall site (.raiseException code ip raw (slot.zeroExtend 32))).map .generic

def bankChecks (emit : Nat → Helper → List Operation) (site : Nat)
    (opts : Options) (ip raw : Word) (slot : BitVec 8) : List Op :=
  let forbidden := [.stI64 (.literal 16) .isr] ++ issue emit site 25 ip raw slot
  let cpl := match opts.cpl with
    | some value => if value = 0 then [] else forbidden
    | none => andIR (.guard 10) .psr (3#64 <<< 32#64) ++
        [.brcondI64 false (.guard 10) 0 10] ++ forbidden ++ [.setLabel 10]
  let virtual := if opts.virtualization then andIR (.guard 11) .psr (1#64 <<< 46#64) ++
    [.brcondI64 false (.guard 11) 0 11] ++ issue emit (site + 1) 33 ip raw slot ++ [.setLabel 11] else []
  cpl ++ virtual

def cFinish (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (stop : Bool)
    (c : CompleteInputs) : List Op :=
  let ip := c.sourceIp + @BUNDLE_SIZE@#64
  let native := if c.nativeDynamic || c.singleStep ||
       !(if c.virtual then c.vaImplemented else c.paImplemented) then
    (cEmitNativeRefs host abi (16 * site + 1) (.i64 ip) .cpuPsr c.sourceIp
      ((c.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32) 0 0).map GenericIR.generic
    else []
  cSuccess host abi (16 * site) c ++ native ++ cExitPrefix c.extract stop none ip ++
    cExit0.map GenericIR.generic

def finish (abi : Abi) (site : Nat) (stop : Bool) (c : CompleteInputs) : List Op :=
  let ip := c.sourceIp + 16
  let trap := if c.nativeDynamic || c.singleStep ||
       !(if c.virtual then c.vaImplemented else c.paImplemented) then
    (emitNativeRefs abi (16 * site + 1) (.i64 ip) .cpuPsr c.sourceIp
      ((c.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32) 0 0).map GenericIR.generic
    else []
  success abi (16 * site) c ++ trap ++ exitPrefix c.extract stop none ip ++ [.generic (.exitTb 0)]

theorem terminalExitPrefix (o : ExtractOptions) (stop : Bool) (ip : Word) :
    cExitPrefix o stop none ip = exitPrefix o stop none ip := by
  have plain : plainAndMask (~~~(3#64 <<< 41#64)) := by unfold plainAndMask; decide
  unfold cExitPrefix exitPrefix
  rw [andIR_plain _ _ _ plain]
  simp [moveIR]

theorem finishPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (stop : Bool) (c : CompleteInputs) : cFinish host abi site stop c = finish abi site stop c := by
  simp [cFinish, finish, successPublication, nativeRefsPublication, terminalExitPrefix, cExit0]

def canIssue (kind : Kind) (stop : Bool) : Bool :=
  match kind with
  | .epc => true
  | _ => stop

def cBody (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : Kind)
    (opts : Options) (x : SelectedInputs) (c : CompleteInputs) : CompleteResult :=
  let exception := cEmitHelper host abi
  let slot := x.prepare.slot
  let raw := x.prepare.raw
  let allocated := c.chaining.allocated.val
  if canIssue kind x.stop then
    let checks := match kind with
      | .bank _ | .rfi => bankChecks exception (16 * site + 10) opts c.sourceIp raw slot
      | _ => []
    let dispatch := (cHelper host abi (16 * site + 12) kind c.sourceIp raw slot).map GenericIR.generic
    let leave := if kind = .rfi then
      (cExit host abi (16 * site + 13) c.chaining.exitOptions).map GenericIR.generic
      else if c.hasSkip then [] else cFinish host abi site x.stop c
    ⟨!c.hasSkip, ⟨allocated, checks ++ dispatch ++ leave⟩⟩
  else
    ⟨!c.hasSkip, ⟨allocated, issue exception (16 * site + 10) 2 c.sourceIp raw slot⟩⟩

def body (abi : Abi) (site : Nat) (kind : Kind) (opts : Options) (x : SelectedInputs)
    (c : CompleteInputs) : CompleteResult :=
  let slot := x.prepare.slot
  let raw := x.prepare.raw
  let allocated := c.chaining.allocated.val
  if canIssue kind x.stop then
    let checks := match kind with
      | .bank _ | .rfi => bankChecks (emitHelper abi) (16 * site + 10) opts c.sourceIp raw slot
      | _ => []
    let dispatch := (helper abi (16 * site + 12) kind c.sourceIp raw slot).map GenericIR.generic
    let leave := if kind = .rfi then
      (exit abi (16 * site + 13) c.chaining.exitOptions).map GenericIR.generic
      else if c.hasSkip then [] else finish abi site x.stop c
    ⟨!c.hasSkip, ⟨allocated, checks ++ dispatch ++ leave⟩⟩
  else
    ⟨!c.hasSkip, ⟨allocated, issue (emitHelper abi) (16 * site + 10) 2 c.sourceIp raw slot⟩⟩

theorem bodyPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : Kind)
    (opts : Options) (x : SelectedInputs) (c : CompleteInputs) :
    cBody host abi site kind opts x c = body abi site kind opts x c := by
  have exception := funext (fun atSite => funext (helperPublication host abi atSite))
  simp [cBody, body, exception, helperCall, finishPublication, exitPublication]

theorem bodyTerminal (abi : Abi) (site : Nat) (kind : Kind) (opts : Options)
    (x : SelectedInputs) (c : CompleteInputs) :
    (body abi site kind opts x c).noReturn = !c.hasSkip := by
  unfold body
  split <;> rfl

-- RFI bypasses the sequential native completion check even on its skipped edge.
def sequentialContext (kind : Kind) (x : SelectedInputs) : SelectedInputs :=
  if kind = .rfi then
    { x with
      prepare := {x.prepare with complete := {x.prepare.complete with nativeDynamic := false, singleStep := false}}
      nextVaImplemented := true
      nextPaImplemented := true }
  else x

def cSelectedSlot (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : Kind)
    (opts : Options) (x : SelectedInputs) : CompleteResult :=
  cEnvelope host abi site (sequentialContext kind x)
    (cConditioned host abi site (enter x.prepare) (kind == .rfi && canIssue kind x.stop) (cBody host abi site kind opts x))

def selectedSlot (abi : Abi) (site : Nat) (kind : Kind)
    (opts : Options) (x : SelectedInputs) : CompleteResult :=
  envelope abi site (sequentialContext kind x) (conditioned abi site (enter x.prepare) (kind == .rfi && canIssue kind x.stop) (body abi site kind opts x))

theorem selectedSlotPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : Kind)
    (opts : Options) (x : SelectedInputs) :
    cSelectedSlot host abi site kind opts x = selectedSlot abi site kind opts x := by
  simp [cSelectedSlot, selectedSlot, envelopePublication,
    conditionedPublication host abi site (enter x.prepare) (kind == .rfi && canIssue kind x.stop) _ _
      (bodyPublication host abi site kind opts x) (bodyTerminal abi site kind opts x)]

def encoding (kind : Kind) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) low high index

def Contract (kind : Kind) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (x : SelectedInputs) (opts : Options)
    (low high ip : Word) (index : BitVec 2),
  let wire := decode kind low high ip index
  let actual := decodedSlot (cSelectedSlot host abi site kind opts) x wire index
    (cStop ((cTemplate low).setWidth 5) index) .short
  let expected := decodedSlot (selectedSlot abi site kind opts) x
    (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) low high ip index)
    index (B1.sdmStop (templateBits low) index) .short
  actual = expected ∧ (encoding kind low high index → actual.isSome = true)

theorem bundlePublication (kind : Kind) : Contract kind := by
  intro host abi site x opts low high ip index
  obtain ⟨equalWire, present⟩ := decoded kind low high ip index
  by_cases admit : encoding kind low high index
  · have live := present.mpr admit
    have stop := shortStop low index admit.1
    rw [← equalWire, stop]
    simp only [decodedSlot, live, if_true, selectedSlotPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (decode kind low high ip index).getLsbD 394 = false := by
      cases live : (decode kind low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

theorem bankZero : Contract (.bank false) := bundlePublication (.bank false)
theorem bankOne : Contract (.bank true) := bundlePublication (.bank true)
theorem clearAll : Contract (.clear false) := bundlePublication (.clear false)
theorem clearPredicates : Contract (.clear true) := bundlePublication (.clear true)
theorem epcPublication : Contract .epc := bundlePublication .epc
theorem rfiPublication : Contract .rfi := bundlePublication .rfi

end IA64Branch.ChainEmission.SystemTerminal
