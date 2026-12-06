/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

set_option maxHeartbeats 3000000

open IA64Alu IA64Add FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

def cUnarySlot (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) (ops : List SlotBookkeeping) :
    Option (List PublishedAluOp) :=
  let data := ops.map PublishedAluOp.bookkeeping
  let nat := ((cOrdinaryPackedNaT (.unary .base .left) i.dst i.r2 i.r3
    o.masksClear o.masksSet o.masksDirty).flatMap (cIrValue o.valueCaps ∘ bindNaTOp)).map
      PublishedAluOp.value
  (publishSlot (sourceTail host abi) o exit site (cSlotProgram s o i [valuePosition] none)).map
    (replaceBody (data ++ nat))

def unarySlot (abi : Abi) (exit : ExitOptions) (site : Nat) (s : IA64Slot.State)
    (o : AluSlotOptions) (i : IA64Tcg.Slot) (ops : List SlotBookkeeping) :
    Option (List PublishedAluOp) :=
  let data := ops.map PublishedAluOp.bookkeeping
  let nat := ((ordinaryPackedNaTSpec (.unary .base .left) i.dst i.r2 i.r3
    o.masksClear o.masksSet o.masksDirty).flatMap (irValueSpec o.valueCaps ∘ bindNaTOp)).map
      PublishedAluOp.value
  (publishSlot (expectedTail abi) o exit site (slotSpec s o i [valuePosition] none)).map
    (replaceBody (data ++ nat))

theorem unarySlotPublication (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions)
    (site : Nat) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (ops : List SlotBookkeeping)
    (flags : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false) :
    cUnarySlot host abi exit site s o i ops = unarySlot abi exit site s o i ops := by
  have lowering : cIrValue o.valueCaps = irValueSpec o.valueCaps :=
    funext (irValue_match o.valueCaps)
  simp [cUnarySlot, unarySlot, packedOrdinary_match, lowering,
    slotProgram_match _ _ _ _ _ flags, sourceTail_matches]

theorem unarySlotTotal (abi : Abi) (exit : ExitOptions) (site : Nat) (s : IA64Slot.State)
    (o : AluSlotOptions) (i : IA64Tcg.Slot) (ops : List SlotBookkeeping) :
    (unarySlot abi exit site s o i ops).isSome = true := by
  simpa [unarySlot] using slotSupported (expectedTail abi) s o exit site i [valuePosition] none

def cMux2Slot (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) : Option (List PublishedAluOp) :=
  cUnarySlot host abi exit site s o i
    (cMux2 (16 * site + 13) (o.valueCaps.supportsLowExtract 16) i.dst i.r2 i.imm)

def mux2Slot (abi : Abi) (exit : ExitOptions) (site : Nat) (s : IA64Slot.State)
    (o : AluSlotOptions) (i : IA64Tcg.Slot) : Option (List PublishedAluOp) :=
  unarySlot abi exit site s o i
    (mux2 (16 * site + 13) (o.valueCaps.supportsLowExtract 16) i.dst i.r2 i.imm)

theorem mux2SlotPublication (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions)
    (site : Nat) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (flags : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false) :
    cMux2Slot host abi exit site s o i = mux2Slot abi exit site s o i := by
  simp [cMux2Slot, mux2Slot, mux2Publication, unarySlotPublication _ _ _ _ _ _ _ _ flags]


def mux2Encoding : Form := .iMajorSeven .i4 1 3 2 (some 2)

def cMux2Bundle (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) (index : BitVec 2) :
    Option (List PublishedAluOp) :=
  let wire := bundleMUX2 low high ip index
  if wire.getLsbD 394 then
    cMux2Slot host abi exit site s {o with nextGroup := cStop (templateBits low) index}
      (emittedRecord wire)
  else none

def publishedMux2 : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) (index : BitVec 2),
  let actual := cMux2Bundle host abi exit site s o low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit mux2Encoding low high ip index
  let expected := if wire.getLsbD 394 then
    mux2Slot abi exit site s {o with nextGroup := templateAddStop (templateBits low) index}
      (emittedRecord wire)
    else none
  actual = expected ∧
    (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit mux2Encoding low high index →
      actual.isSome = true)

theorem mux2BundlePublication : publishedMux2 := by
  intro host abi exit site s o low high ip index
  obtain ⟨equalWire, present⟩ := MUX2_complete low high ip index
  change _ = (if (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    mux2Encoding low high ip index).getLsbD 394 then _ else none) ∧ _
  rw [show aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit mux2Encoding low high ip index =
    bundleMUX2 low high ip index from equalWire.symm]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    mux2Encoding low high index
  · have live := present.mpr admitted
    have stop := emittedStop_matches (templateBits low) index admitted.1
    let decoded := emittedRecord (bundleMUX2 low high ip index)
    have flags : decoded.malformed = false ∧ decoded.illegalPlacement = false ∧
        decoded.reservedField = false ∧ decoded.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have exactSlot := mux2SlotPublication host abi exit site s
      {o with nextGroup := templateAddStop (templateBits low) index} decoded flags
    refine ⟨?_, fun _ => ?_⟩
    · simp only [cMux2Bundle, live, if_true, stop]
      exact exactSlot
    · rw [cMux2Bundle, if_pos live, stop, exactSlot]
      exact unarySlotTotal _ _ _ _ _ _ _
  · have dead : (bundleMUX2 low high ip index).getLsbD 394 = false := by
      cases live : (bundleMUX2 low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cMux2Bundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

end IA64Simd.Emission
