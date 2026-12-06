/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace RseSystemEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Flags GenericIR LinearOp Label)
open NativeTransferEmission (Options cHelper helper illegal)
open IA64GenericBookkeeping (andIR moveIR)
open IA64GenericTail (Abi Ref Operand Operation)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

inductive Kind where
  | cover | flush | load
  deriving DecidableEq

def format : Kind → Form
  | .cover => .branch (.system 2)
  | .flush => .mSystem 0 12 .rse
  | .load => .mSystem 0 10 .rse

def decode : Kind → Word → Word → Word → BitVec 2 → Observation
  | .cover => bundleCOVER
  | .flush => bundleFLUSHRS
  | .load => bundleLOADRS

def encoding (kind : Kind) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) low high index

theorem decodeContract (kind : Kind) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) (decode kind) := by
  cases kind
  · exact COVER_complete
  · exact FLUSHRS_complete
  · exact LOADRS_complete

def rawOperands := VirtualSwitchEmission.rawOperands

theorem recordPublication (kind : Kind) (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    IA64Add.projectedADD (aRecord (format kind) u raw ip (index.zeroExtend 8)) = rawOperands raw ip index := by
  let wire := aRecord (format kind) u raw ip (index.zeroExtend 8)
  have fields : wire.extractLsb' 210 7 = 0 ∧ wire.extractLsb' 202 7 = 0 ∧
      wire.extractLsb' 194 7 = 0 ∧ wire.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧
      wire.extractLsb' 234 64 = ip ∧ wire.extractLsb' 226 2 = index ∧
      wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    cases kind <;> dsimp [wire, format, aRecord, aR1, aR2, aR3, aQualifier, reg] <;> bv_decide
  rcases fields with ⟨r1, r2, r3, qp, addr, sl, bits⟩
  change IA64Add.projectedADD wire = _
  simp [IA64Add.projectedADD, IA64Add.wireRI, rawOperands, VirtualSwitchEmission.rawOperands,
    r1, r2, r3, qp, addr, sl, bits]

def callRefs (kind : Kind) (i : IA64Tcg.Slot) : List Ref :=
  match kind with
  | .cover | .flush => [.env]
  | .load => [.env, .i64 i.ip, .i64 i.raw, .i32 (BitVec.ofNat 32 i.ri.val)]

def cCall (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : Kind)
    (i : IA64Tcg.Slot) : List Operation :=
  let wrapper := match kind with
    | .cover => IA64HelperEmitters.compiled_cover_rse host
    | .flush => IA64HelperEmitters.compiled_flushrs_rse host
    | .load => IA64HelperEmitters.compiled_loadrs_rse host
  let args := callRefs kind i
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (args[field.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map operand).toList
    (wrapper.inputs.map operand) wrapper.metadata

def call (abi : Abi) (site : Nat) (kind : Kind) (i : IA64Tcg.Slot) : List Operation :=
  match kind with
  | .cover =>
    IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩]
      ⟨"helper_info_cover_rse", "helper_cover_rse", "void (CPUArchState *)", "cover_rse", 48, 0⟩
  | .flush =>
    IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩]
      ⟨"helper_info_flushrs_rse", "helper_flushrs_rse", "void (CPUArchState *)", "flushrs_rse", 48, 0⟩
  | .load =>
    IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, .i64 i.ip⟩, ⟨.i64, .i64 i.raw⟩,
      ⟨.i32, .i32 (BitVec.ofNat 32 i.ri.val)⟩]
      ⟨"helper_info_loadrs_rse", "helper_loadrs_rse",
       "void (CPUArchState *, uint64_t, uint64_t, uint32_t)", "loadrs_rse", 10544, 0⟩

theorem callPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : Kind)
    (i : IA64Tcg.Slot) : cCall host abi site kind i = call abi site kind i := by
  cases host <;> cases kind <;> simp only [cCall, IA64GenericTail.callPublication] <;> rfl

def canIssue (kind : Kind) (startGroup stop : Bool) : Bool :=
  match kind with
  | .cover => stop
  | _ => startGroup

def coverGuard (issue : Nat → IA64GenericTail.Helper → List GenericIR) (f : Options) (site : Nat)
    (kind : Kind) (i : IA64Tcg.Slot) : List GenericIR :=
  if kind = .cover ∧ f.virtualization then
    let tmp := IA64GenericBookkeeping.TcgValue.guard Label.virtualGood
    andIR tmp .psr ((3#64 <<< 32#64) ||| (1#64 <<< 46#64)) ++
      [.brcondI64 true tmp (1#64 <<< 46#64) .virtualGood] ++ moveIR .ip (.literal i.ip) ++
      issue site (.raiseException 33 i.ip i.raw (BitVec.ofNat 32 i.ri.val)) ++ [.setLabel .virtualGood]
  else []

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat) (kind : Kind)
    (legal : Bool) (i : IA64Tcg.Slot) : List GenericIR :=
  if legal then
    coverGuard (cHelper host f) f site kind i ++ (cCall host f.abi (site + 1) kind i).map .generic
  else illegal (cHelper host f) site i

def body (f : Options) (site : Nat) (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot) : List GenericIR :=
  if legal then
    coverGuard (helper f) f site kind i ++ (call f.abi (site + 1) kind i).map .generic
  else illegal (helper f) site i

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat) (kind : Kind)
    (legal : Bool) (i : IA64Tcg.Slot) : cBody host f site kind legal i = body f site kind legal i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, body, issue, callPublication]

def cLower (host : IA64HelperEmitters.Host) (f : Options) (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody host f (12 * site) kind legal i)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (12 * site) op

def lower (f : Options) (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (body f (12 * site) kind legal i)
  | _ => NativeRegisterEmission.lower f.toGenericOptions (12 * site) op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options)
    (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot) (site : Nat) (op : LinearOp) :
    cLower host f kind legal i site op = lower f kind legal i site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, bodyPublication, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f kind legal i) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (if !legal && VirtualSwitchEmission.cTerminal flags i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.cI24Slot i flags stop))

def slot (f : Options) (flags : Flags) (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot) (stop : Bool) :
    Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f kind legal i) 0
    (NativeRegisterEmission.linear 0x28e000000000 (if !legal && VirtualSwitchEmission.terminal flags i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.i24SlotIR i flags stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot) (stop : Bool) : cSlot host f flags kind legal i stop = slot f flags kind legal i stop := by
  have lowered := funext (fun site => funext (lowerPublication host f kind legal i site))
  simp [cSlot, slot, NativeRegisterEmission.i24Slot_matches, VirtualSwitchEmission.terminalPublication, lowered]
  rfl

private theorem lowerSupported (f : Options) (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) (ok : NativeRegisterEmission.Supported op) :
    (lower f kind legal i site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (12 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (f : Options) (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot)
    (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower f kind legal i) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f kind legal i site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f kind legal i site hd <;>
      cases t : NativeRegisterEmission.publish (lower f kind legal i) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

theorem slotTotal (f : Options) (flags : Flags) (kind : Kind) (legal : Bool) (i : IA64Tcg.Slot) (stop : Bool) :
    (slot f flags kind legal i stop).isSome = true := by
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  have fromInternal := List.fst_mem_of_mem_zipIdx item
  by_cases ends : !legal && VirtualSwitchEmission.terminal flags i
  · have supported : NativeRegisterEmission.SupportedOps (UserMaskImmediateEmission.faultPrefix i flags) := by
      intro before occurs atCode rawOp lowered
      simp only [UserMaskImmediateEmission.faultPrefix, List.mem_append, List.mem_cons, List.not_mem_nil, or_false,
        List.mem_singleton] at occurs
      rcases occurs with ((rfl | rfl) | captures) | rfl
      · exact NativeRegisterEmission.knownSupported _ _ atCode [] rawOp lowered
      · exact NativeRegisterEmission.debugSupported _ _ _ atCode [] rawOp lowered
      · cases saving : flags.context.trackSuppression <;> simp [saving] at captures
        subst before
        simp [NativeRegisterEmission.linearOne] at lowered
        subst rawOp
        intro opts site
        rfl
      · simp [NativeRegisterEmission.linearOne] at lowered
        subst rawOp
        intro opts site
        rfl
    rw [if_pos ends] at fromInternal
    exact supported op fromInternal atOp raw selected
  · rw [if_neg ends] at fromInternal
    exact NativeRegisterEmission.supportedSlot _ _ _ op fromInternal atOp raw selected

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (kind : Kind)
    (startGroup : Bool) (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := decode kind low high ip index
  let stop := cStop (templateBits low) index
  if wire.getLsbD 394 then
    cSlot host f flags kind (canIssue kind startGroup stop) (IA64Add.projectedADD wire) stop
  else none

def Contract (kind : Kind) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (startGroup : Bool)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags kind startGroup low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) low high ip index
  let stop := IA64Add.templateAddStop (templateBits low) index
  let expected := if wire.getLsbD 394 then
    slot f flags kind (canIssue kind startGroup stop) (rawOperands (slotBits low high index) ip index) stop
    else none
  actual = expected ∧ (encoding kind low high index → actual.isSome = true)

theorem bundlePublication (kind : Kind) : Contract kind := by
  intro host f flags startGroup low high ip index
  obtain ⟨equalWire, present⟩ := decodeContract kind low high ip index
  rw [← equalWire]
  by_cases admitted : encoding kind low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : IA64Add.projectedADD (decode kind low high ip index) =
        rawOperands (slotBits low high index) ip index := by
      rw [equalWire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands, slotPublication, slotTotal, and_self, implies_true]
  · have dead : (decode kind low high ip index).getLsbD 394 = false := by
      cases live : (decode kind low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

theorem coverPublication : Contract .cover := bundlePublication .cover
theorem flushPublication : Contract .flush := bundlePublication .flush
theorem loadPublication : Contract .load := bundlePublication .load

end RseSystemEmission
