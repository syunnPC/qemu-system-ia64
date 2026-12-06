/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

theorem leadingZeroWrapper_matches (host : IA64HelperEmitters.Host) :
    cLeadingZeroWrapper host = IA64HelperEmitters.expected leadingZeroHelper := by
  cases host <;> decide

private theorem leadingZeroValues_match (cap : Bool) (dst src : ValueArgument) :
    cLeadingZeroOps cap dst src = leadingZeroValueSpec cap dst src := by
  cases cap <;> rfl

private theorem leadingZeroFields_match (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      leadingZeroFormat low high index) :
    emittedRecord (bundleCLZ low high ip index) = leadingZeroFields (slotBits low high index) ip index := by
  rw [(CLZ_complete low high ip index).1]
  change emittedRecord (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    leadingZeroFormat low high ip index) = _
  obtain ⟨valid, range, unit, bits⟩ := encoding
  have iUnitSelected : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits low) index = iUnit := unit
  simp only [aBundle, if_pos (And.intro valid range), aOpcode, if_pos (And.intro unit bits),
    leadingZeroFields]
  rw [iUnitSelected]

private def cLeadingZeroBody (cap : Bool) (i : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if i.dst = 0 then [] else cLeadingZeroOps cap (.gr i.dst) (grInput i.r3)
  value ++ List.flatMap (cIrValue o.valueCaps ∘ bindNaTOp)
    (cOrdinaryPackedNaT (.unary .optimized .right) i.dst i.r2 i.r3 o.masksClear o.masksSet o.masksDirty)

private def leadingZeroBodySpec (cap : Bool) (i : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if i.dst = 0 then [] else leadingZeroValueSpec cap (.gr i.dst) (grInput i.r3)
  value ++ List.flatMap (irValueSpec o.valueCaps ∘ bindNaTOp)
    (ordinaryPackedNaTSpec (.unary .optimized .right) i.dst i.r2 i.r3 o.masksClear o.masksSet o.masksDirty)

private theorem leadingZeroBody_matches (cap : Bool) (i : IA64Tcg.Slot) (o : AluSlotOptions) :
    cLeadingZeroBody cap i o = leadingZeroBodySpec cap i o := by
  have wrappers : cIrValue o.valueCaps = irValueSpec o.valueCaps := funext (irValue_match o.valueCaps)
  simp only [cLeadingZeroBody, leadingZeroBodySpec, leadingZeroValues_match, wrappers, packedOrdinary_match]

def cLeadingZeroSlot (s : IA64Slot.State) (o : AluSlotOptions) (cpuid : Word) (cap : Bool)
    (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let wire := bundleCLZ low high ip index
  if wire.getLsbD 394 then
    let slot := emittedRecord wire
    some (if cCzReject cpuid true then cUnsupportedClz s o slot
      else cSlotProgram s o slot (cLeadingZeroBody cap slot o) none)
  else none

def leadingZeroSlotSpec (s : IA64Slot.State) (o : AluSlotOptions) (cpuid : Word) (cap : Bool)
    (raw : Slot) (ip : Word) (index : BitVec 2) : List AluSlotOp :=
  let slot := leadingZeroFields raw ip index
  if integerUnsupported .cz cpuid true then unavailableFeatureSpec s o slot
  else slotSpec s o slot (leadingZeroBodySpec cap slot o) none

theorem publish_CLZ (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) (cpuid : Word) (cap : Bool)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let assigned := aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit leadingZeroFormat low high index
    let actual := (cLeadingZeroSlot s o cpuid cap low high ip index).bind (publishSlot (sourceTail host abi) o exit site)
    let expected := publishSlot (expectedTail abi) o exit site (leadingZeroSlotSpec s o cpuid cap (slotBits low high index) ip index)
    ((assigned → actual = expected ∧ actual.isSome = true) ∧ (¬ assigned → actual = none)) ∧
      cLeadingZeroWrapper host = IA64HelperEmitters.expected leadingZeroHelper := by
  dsimp only
  refine ⟨⟨?_, ?_⟩, leadingZeroWrapper_matches host⟩
  · intro encoding
    have present := (CLZ_complete low high ip index).2.mpr encoding
    have fields := leadingZeroFields_match low high ip index encoding
    have flags : let d := leadingZeroFields (slotBits low high index) ip index
        d.malformed = false ∧ d.illegalPlacement = false ∧
        d.reservedField = false ∧ d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have emitted :
        cLeadingZeroSlot s o cpuid cap low high ip index =
          some (leadingZeroSlotSpec s o cpuid cap (slotBits low high index) ip index) := by
      simp only [cLeadingZeroSlot, present, if_true, fields, leadingZeroBody_matches, leadingZeroSlotSpec,
        slotProgram_match _ _ _ _ _ flags, czReject_matches]
      split <;> simp only [cUnsupportedClz, unavailableFeature_matches]
    simp only [emitted, Option.bind_some, sourceTail_matches]
    refine ⟨rfl, ?_⟩
    unfold leadingZeroSlotSpec
    split
    · exact unavailableFeature_supported _ _ _ _ _ _
    · exact slotSupported _ _ _ _ _ _ _ _
  · intro absent
    have invalid : (bundleCLZ low high ip index).getLsbD 394 = false := by
      cases h : (bundleCLZ low high ip index).getLsbD 394
      · rfl
      · exact False.elim (absent ((CLZ_complete low high ip index).2.mp h))
    simp only [cLeadingZeroSlot, invalid, Bool.false_eq_true, if_false, Option.bind_none]
    rfl

end IA64Alu
