/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace AllocateEmission

open IA64GenericTail (Abi Operand Ref Operation)
open NativeRegisterEmission (Flags GenericIR)
open FullDecodeSpec FullDecodeImplementation

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

def pack (sof sol : BitVec 7) (sor : BitVec 4) : Word :=
  (sor ++ sol ++ sof).zeroExtend 64

def cFields (packed : Word) : BitVec 32 × BitVec 32 × BitVec 32 :=
  ((packed >>> 0#64 &&& 0x7f#64).setWidth 32,
   (packed >>> 7#64 &&& 0x7f#64).setWidth 32,
   (packed >>> 14#64 &&& 0xf#64).setWidth 32)

def cFrameValid (packed : Word) : Bool :=
  let (sof, sol, sor) := cFields packed
  decide (sof ≤ 96 ∧ sol ≤ sof ∧ sor <<< 3#32 ≤ sof)

def frameValid (sof sol : BitVec 7) (sor : BitVec 4) : Bool :=
  decide (sof ≤ 96 ∧ sol ≤ sof ∧ sor.zeroExtend 7 <<< 3#7 ≤ sof)

theorem frameGuardPublication (sof sol : BitVec 7) (sor : BitVec 4) :
    cFrameValid (pack sof sol sor) = frameValid sof sol sor := by
  unfold cFrameValid cFields pack frameValid
  bv_decide

def cDestinationValid (r : Fin 128) (packed : Word) : Bool :=
  let dst := BitVec.ofNat 32 r.val
  let sof := (cFields packed).1
  decide (dst ≠ 0 ∧ ¬(dst ≥ 32 ∧ dst - 32 ≥ sof))

def destinationValid (r : Fin 128) (sof : BitVec 7) : Bool :=
  let dst := BitVec.ofNat 7 r.val
  decide (dst ≠ 0 ∧ dst.zeroExtend 8 < 32#8 + sof.zeroExtend 8)

theorem destinationGuardPublication (r : Fin 128) (sof sol : BitVec 7) (sor : BitVec 4) :
    cDestinationValid r (pack sof sol sor) = destinationValid r sof := by
  have filled : BitVec.ofNat 32 r.val = (BitVec.ofNat 7 r.val).zeroExtend 32 := by
    apply BitVec.eq_of_toNat_eq
    simp only [BitVec.toNat_ofNat, BitVec.toNat_setWidth]
    rw [Nat.mod_eq_of_lt r.isLt, Nat.mod_eq_of_lt (show r.val < 2^32 by omega)]
  unfold cDestinationValid destinationValid
  rw [filled]
  generalize BitVec.ofNat 7 r.val = dst
  unfold cFields pack
  bv_decide

def cPayload (packed : Word) : BitVec 32 :=
  let (sof, sol, sor) := cFields packed
  sof ||| (sol <<< 7#32) ||| (sor <<< 14#32)

theorem payloadPublication (sof sol : BitVec 7) (sor : BitVec 4) :
    cPayload (pack sof sol sor) = (sor ++ sol ++ sof).zeroExtend 32 := by
  unfold cPayload cFields pack
  bv_decide

def cCall (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (r : Fin 128)
    (packed ip : Word) (slot : BitVec 32) : List Operation :=
  let wrapper := IA64HelperEmitters.compiled_alloc_rse host
  let args := [Ref.env, .i32 (BitVec.ofNat 32 r.val), .i32 (cPayload packed), .i64 ip, .i32 slot]
  let operand := fun arg : IA64HelperEmitters.Operand =>
    Operand.mk arg.conversion (args[arg.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map operand).toList
    (wrapper.inputs.map operand) wrapper.metadata

def call (abi : Abi) (site : Nat) (r : Fin 128) (sof sol : BitVec 7) (sor : BitVec 4)
    (ip : Word) (slot : BitVec 32) : List Operation :=
  IA64GenericTail.appendCall abi site []
    [⟨.ptr, .env⟩, ⟨.i32, .i32 (BitVec.ofNat 32 r.val)⟩,
     ⟨.i32, .i32 ((sor ++ sol ++ sof).zeroExtend 32)⟩, ⟨.i64, .i64 ip⟩, ⟨.i32, .i32 slot⟩]
    ⟨"helper_info_alloc_rse", "helper_alloc_rse",
     "void (CPUArchState *, uint32_t, uint32_t, uint64_t, uint32_t)", "alloc_rse", 83120, 0⟩

theorem callPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (r : Fin 128)
    (sof sol : BitVec 7) (sor : BitVec 4) (ip : Word) (slot : BitVec 32) :
    cCall host abi site r (pack sof sol sor) ip slot = call abi site r sof sol sor ip slot := by
  cases host <;> simp only [cCall, IA64GenericTail.callPublication, payloadPublication] <;> rfl


open NativeTransferEmission (Options cHelper helper illegal)
open NativeRegisterEmission (LinearOp)

def decoded (wire : Observation) : IA64Tcg.Slot :=
  {IA64Add.projectedADD wire with imm := wire.extractLsb' 82 64}

def fields (i : IA64Tcg.Slot) : BitVec 7 × BitVec 7 × BitVec 4 :=
  (i.imm.extractLsb' 0 7, i.imm.extractLsb' 7 7, i.imm.extractLsb' 14 4)

def cLegal (startsGroup : Bool) (i : IA64Tcg.Slot) : Bool :=
  startsGroup && cDestinationValid i.dst i.imm && cFrameValid i.imm

def legal (startsGroup : Bool) (i : IA64Tcg.Slot) : Bool :=
  let (sof, sol, sor) := fields i
  startsGroup && destinationValid i.dst sof && frameValid sof sol sor

theorem legalPublication (startsGroup : Bool) (i : IA64Tcg.Slot)
    (bits : i.imm = pack (fields i).1 (fields i).2.1 (fields i).2.2) :
    cLegal startsGroup i = legal startsGroup i := by
  have dst := destinationGuardPublication i.dst (fields i).1 (fields i).2.1 (fields i).2.2
  have frame := frameGuardPublication (fields i).1 (fields i).2.1 (fields i).2.2
  rw [← bits] at dst frame
  simp [cLegal, legal, dst, frame]

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (startsGroup : Bool) (i : IA64Tcg.Slot) : List GenericIR :=
  if i.qp = 0 && cLegal startsGroup i then
    (cCall host f.abi site i.dst i.imm i.ip (BitVec.ofNat 32 i.ri.val)).map .generic
  else illegal (cHelper host f) site i

def body (f : Options) (site : Nat) (startsGroup : Bool) (i : IA64Tcg.Slot) : List GenericIR :=
  let (sof, sol, sor) := fields i
  if i.qp = 0 && legal startsGroup i then
    (call f.abi site i.dst sof sol sor i.ip (BitVec.ofNat 32 i.ri.val)).map .generic
  else illegal (helper f) site i

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (startsGroup : Bool) (i : IA64Tcg.Slot)
    (bits : i.imm = pack (fields i).1 (fields i).2.1 (fields i).2.2) :
    cBody host f site startsGroup i = body f site startsGroup i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  have typed := callPublication host f.abi site i.dst (fields i).1 (fields i).2.1 (fields i).2.2
    i.ip (BitVec.ofNat 32 i.ri.val)
  rw [← bits] at typed
  simp [cBody, body, legalPublication startsGroup i bits, typed, issue]

theorem recordImmediate (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    (decoded (aRecord .mAllocate u raw ip (index.zeroExtend 8))).imm =
      pack (raw.extractLsb' 13 7) (raw.extractLsb' 20 7) (raw.extractLsb' 27 4) := by
  dsimp [decoded, aRecord, aRecordTail, aImm, pack]
  bv_decide

theorem decodedPacked (low high ip : Word) (index : BitVec 2)
    (valid : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit .mAllocate low high index) :
    let i := decoded (bundleALLOC low high ip index)
    i.imm = pack (fields i).1 (fields i).2.1 (fields i).2.2 := by
  dsimp only
  have immediate : (decoded (bundleALLOC low high ip index)).imm =
      pack ((slotBits low high index).extractLsb' 13 7) ((slotBits low high index).extractLsb' 20 7)
        ((slotBits low high index).extractLsb' 27 4) := by
    rw [(ALLOC_complete low high ip index).1]
    obtain ⟨tpl, bounded, unit, bits⟩ := valid
    simp only [aBundle, if_pos (And.intro tpl bounded), aOpcode, if_pos (And.intro unit bits),
      recordImmediate]
  simp only [fields, immediate, pack]
  bv_decide


theorem decoder_has_legal_instance :
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit .mAllocate
      0x58000000800#64 0#64 0#2 := by
  unfold aBundleEncoding formUnit aEncoding
  decide

theorem decodedSlot (low high : Word) (index : BitVec 2)
    (admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      .mAllocate low high index) : index = 0 ∨ index = 1 := by
  obtain ⟨_, _, inUnit, _⟩ := admitted
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits low) index = mUnit := inUnit
  revert unit
  generalize templateBits low = code
  unfold templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
  bv_decide


def cTerminal (flags : Flags) (startsGroup : Bool) (i : IA64Tcg.Slot) : Bool :=
  i.qp != 0 || (!cLegal startsGroup i && VirtualSwitchEmission.cTerminal flags i)

def terminal (flags : Flags) (startsGroup : Bool) (i : IA64Tcg.Slot) : Bool :=
  i.qp != 0 || (!legal startsGroup i && VirtualSwitchEmission.terminal flags i)

theorem terminalPublication (flags : Flags) (startsGroup : Bool) (i : IA64Tcg.Slot)
    (bits : i.imm = pack (fields i).1 (fields i).2.1 (fields i).2.2) :
    cTerminal flags startsGroup i = terminal flags startsGroup i := by
  simp [cTerminal, terminal, legalPublication startsGroup i bits, VirtualSwitchEmission.terminalPublication]

def cLower (host : IA64HelperEmitters.Host) (f : Options) (startsGroup : Bool) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody host f (12 * site) startsGroup i)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (12 * site) op

def lower (f : Options) (startsGroup : Bool) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (body f (12 * site) startsGroup i)
  | _ => NativeRegisterEmission.lower f.toGenericOptions (12 * site) op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options)
    (startsGroup : Bool) (i : IA64Tcg.Slot) (site : Nat) (op : LinearOp)
    (bits : i.imm = pack (fields i).1 (fields i).2.1 (fields i).2.2) :
    cLower host f startsGroup i site op = lower f startsGroup i site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, bodyPublication host f _ startsGroup i bits, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (startsGroup : Bool) (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f startsGroup i) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (if cTerminal flags startsGroup i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.cI24Slot i flags stop))

def slot (f : Options) (flags : Flags) (startsGroup : Bool) (i : IA64Tcg.Slot) (stop : Bool) :
    Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f startsGroup i) 0
    (NativeRegisterEmission.linear 0x28e000000000 (if terminal flags startsGroup i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.i24SlotIR i flags stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (startsGroup : Bool) (i : IA64Tcg.Slot) (stop : Bool)
    (bits : i.imm = pack (fields i).1 (fields i).2.1 (fields i).2.2) : cSlot host f flags startsGroup i stop = slot f flags startsGroup i stop := by
  have lowered := funext (fun site => funext (fun op => lowerPublication host f startsGroup i site op bits))
  simp [cSlot, slot, NativeRegisterEmission.i24Slot_matches, terminalPublication flags startsGroup i bits, lowered]
  rfl

private theorem lowerSupported (f : Options) (startsGroup : Bool) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) (ok : NativeRegisterEmission.Supported op) :
    (lower f startsGroup i site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (12 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (f : Options) (startsGroup : Bool) (i : IA64Tcg.Slot)
    (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower f startsGroup i) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f startsGroup i site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f startsGroup i site hd <;>
      cases t : NativeRegisterEmission.publish (lower f startsGroup i) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

theorem slotTotal (f : Options) (flags : Flags) (startsGroup : Bool) (i : IA64Tcg.Slot) (stop : Bool) :
    (slot f flags startsGroup i stop).isSome = true := by
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  have fromInternal := List.fst_mem_of_mem_zipIdx item
  by_cases ends : terminal flags startsGroup i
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


def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (startsGroup : Bool)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := bundleALLOC low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags startsGroup (decoded wire) (cStop (templateBits low) index)
  else none

def Contract : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (startsGroup : Bool)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags startsGroup low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit .mAllocate low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags startsGroup (decoded wire) (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    .mAllocate low high index → actual.isSome = true)

theorem bundlePublication : Contract := by
  intro host f flags startsGroup low high ip index
  obtain ⟨wire, present⟩ := ALLOC_complete low high ip index
  rw [← wire]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit .mAllocate low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have packed := decodedPacked low high ip index admitted
    simp only [cBundle, live, if_true, stop]
    rw [slotPublication _ _ _ _ _ _ packed]
    exact ⟨rfl, fun _ => slotTotal _ _ _ _ _⟩
  · have dead : (bundleALLOC low high ip index).getLsbD 394 = false := by
      cases live : (bundleALLOC low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

end AllocateEmission
