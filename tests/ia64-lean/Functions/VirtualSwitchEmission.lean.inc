/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace VirtualSwitchEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Flags GenericIR LinearOp)
open NativeTransferEmission (Options cHelper helper checkPrivilege illegal)
open IA64GenericBookkeeping (moveIR)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

def format : Form := .branch .virtualSwitch

def decode := bundleVMSW

def encoding (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format low high index

theorem decodeContract :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format decode :=
  VMSW_complete

def rawOperands (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  ⟨0, 0, 0, (raw.extractLsb' 0 6).toFin, 0, ip, Fin.ofNat' 3 index.toNat,
    raw.zeroExtend 64, false, false, false, false⟩

theorem recordPublication (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    IA64Add.projectedADD (aRecord format u raw ip (index.zeroExtend 8)) =
      rawOperands raw ip index := by
  let wire := aRecord format u raw ip (index.zeroExtend 8)
  have fields : wire.extractLsb' 210 7 = 0 ∧ wire.extractLsb' 202 7 = 0 ∧
      wire.extractLsb' 194 7 = 0 ∧ wire.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧
      wire.extractLsb' 234 64 = ip ∧ wire.extractLsb' 226 2 = index ∧
      wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp [wire, format, aRecord, aR1, aR2, aR3, aQualifier, reg]
    bv_decide
  rcases fields with ⟨r1, r2, r3, qp, addr, sl, bits⟩
  change IA64Add.projectedADD wire = _
  simp [IA64Add.projectedADD, IA64Add.wireRI, rawOperands, r1, r2, r3, qp, addr, sl, bits]

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (i : IA64Tcg.Slot) : List GenericIR :=
  let issue := cHelper host f
  if f.virtualization then
    checkPrivilege issue f site i ++ moveIR .ip (.literal i.ip) ++
      issue (site + 1) (.raiseException 33 i.ip i.raw (BitVec.ofNat 32 i.ri.val))
  else illegal issue site i

def body (f : Options) (site : Nat) (i : IA64Tcg.Slot) : List GenericIR :=
  let ri := BitVec.ofNat 32 i.ri.val
  if f.virtualization then
    checkPrivilege (helper f) f site i ++ [.movI64 .ip (.literal i.ip)] ++
      helper f (site + 1) (.raiseException 33 i.ip i.raw ri)
  else [.movI64 .ip (.literal i.ip)] ++ helper f site (.raiseException 2 i.ip i.raw ri)

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (i : IA64Tcg.Slot) : cBody host f site i = body f site i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, body, issue, illegal, moveIR]

def cTerminal (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  let fact := NativeRegisterEmission.cFact flags.zero flags.one i.qp
  fact != some false && (i.qp == 0 || fact == some true)

def terminal (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  match NativeRegisterEmission.specFact flags.zero flags.one i.qp with
  | some false => false
  | some true => true
  | none => i.qp == 0

theorem terminalPublication (flags : Flags) (i : IA64Tcg.Slot) :
    cTerminal flags i = terminal flags i := by
  rw [cTerminal, NativeRegisterEmission.cachedQualifier_matches]
  cases known : NativeRegisterEmission.specFact flags.zero flags.one i.qp with
  | none =>
    have active : ((none : Option Bool) != some false) = true := rfl
    simp [terminal, known, active]
  | some value => cases value <;> simp [terminal, known]

def cLower (host : IA64HelperEmitters.Host) (f : Options) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody host f (12 * site) i)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (12 * site) op

def lower (f : Options) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (body f (12 * site) i)
  | _ => NativeRegisterEmission.lower f.toGenericOptions (12 * site) op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options)
    (i : IA64Tcg.Slot) (site : Nat) (op : LinearOp) :
    cLower host f i site op = lower f i site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, bodyPublication, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f i) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (if cTerminal flags i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.cI24Slot i flags stop))

def slot (f : Options) (flags : Flags) (i : IA64Tcg.Slot) (stop : Bool) :
    Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f i) 0
    (NativeRegisterEmission.linear 0x28e000000000 (if terminal flags i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.i24SlotIR i flags stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (i : IA64Tcg.Slot) (stop : Bool) : cSlot host f flags i stop = slot f flags i stop := by
  have lowered := funext (fun site => funext (lowerPublication host f i site))
  simp [cSlot, slot, NativeRegisterEmission.i24Slot_matches, terminalPublication, lowered]
  rfl

private theorem lowerSupported (f : Options) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) (ok : NativeRegisterEmission.Supported op) :
    (lower f i site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (12 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (f : Options) (i : IA64Tcg.Slot)
    (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower f i) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f i site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f i site hd <;>
      cases t : NativeRegisterEmission.publish (lower f i) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

theorem slotTotal (f : Options) (flags : Flags) (i : IA64Tcg.Slot) (stop : Bool) :
    (slot f flags i stop).isSome = true := by
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  have fromInternal := List.fst_mem_of_mem_zipIdx item
  by_cases ends : terminal flags i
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

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := decode low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags (IA64Add.projectedADD wire) (cStop (templateBits low) index)
  else none

def Contract : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags (rawOperands (slotBits low high index) ip index)
      (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (encoding low high index → actual.isSome = true)

theorem bundlePublication : Contract := by
  intro host f flags low high ip index
  obtain ⟨equalWire, present⟩ := decodeContract low high ip index
  rw [← equalWire]
  by_cases admitted : encoding low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : IA64Add.projectedADD (decode low high ip index) =
        rawOperands (slotBits low high index) ip index := by
      rw [equalWire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands, slotPublication, slotTotal, and_self, implies_true]
  · have dead : (decode low high ip index).getLsbD 394 = false := by
      cases live : (decode low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

end VirtualSwitchEmission
