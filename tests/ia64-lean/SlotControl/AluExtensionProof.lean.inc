/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

private theorem extensionValue_matches (tag : ExtensionOpcode) (caps : ValueCapabilities)
    (canSign : Nat → Bool) (dst src : ValueArgument) :
    cExtensionOps caps canSign (cExtension tag) dst src =
      extendValueSpec caps canSign (extensionSpec tag) dst src := by
  cases tag <;> rfl

private theorem extensionFields_match (tag : ExtensionOpcode) (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (extensionFormat tag) low high index) :
    emittedRecord (extensionDecode tag low high ip index) =
      extensionFields tag (slotBits low high index) ip index := by
  rw [(extensionDecode_complete tag low high ip index).1]
  obtain ⟨valid, range, unit, bits⟩ := encoding
  simp only [aBundle, if_pos (And.intro valid range), aOpcode, if_pos (And.intro unit bits),
    extensionFields]
  have iUnitSelected : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits low) index = iUnit := by
    cases tag <;> exact unit
  rw [iUnitSelected]

private def cExtensionBody (policy : ValueCapabilities) (signedExtract : Nat → Bool)
    (tag : ExtensionOpcode) (slot : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if slot.dst = 0 then [] else
    cExtensionOps policy signedExtract (cExtension tag) (.gr slot.dst) (grInput slot.r3)
  value ++ List.flatMap (cIrValue policy ∘ bindNaTOp)
    (cOrdinaryPackedNaT (.unary .optimized .right) slot.dst slot.r2 slot.r3
      o.masksClear o.masksSet o.masksDirty)

private def extensionBodySpec (signedExtract : Nat → Bool) (tag : ExtensionOpcode)
    (slot : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if slot.dst = 0 then [] else
    extendValueSpec o.valueCaps signedExtract (extensionSpec tag) (.gr slot.dst) (grInput slot.r3)
  value ++ List.flatMap (irValueSpec o.valueCaps ∘ bindNaTOp)
    (ordinaryPackedNaTSpec (.unary .optimized .right) slot.dst slot.r2 slot.r3
      o.masksClear o.masksSet o.masksDirty)

private theorem extensionBody_matches (signedExtract : Nat → Bool) (tag : ExtensionOpcode)
    (slot : IA64Tcg.Slot) (o : AluSlotOptions) :
    cExtensionBody o.valueCaps signedExtract tag slot o = extensionBodySpec signedExtract tag slot o := by
  have wrappers : cIrValue o.valueCaps = irValueSpec o.valueCaps := funext (irValue_match o.valueCaps)
  simp only [cExtensionBody, extensionBodySpec, extensionValue_matches, wrappers, packedOrdinary_match]

def cExtensionSlot (s : IA64Slot.State) (o : AluSlotOptions) (signedExtract : Nat → Bool)
    (tag : ExtensionOpcode) (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let wire := extensionDecode tag low high ip index
  if wire.getLsbD 394 then
    let slot := emittedRecord wire
    some (cSlotProgram s o slot (cExtensionBody o.valueCaps signedExtract tag slot o) none)
  else none

def extensionSlotSpec (s : IA64Slot.State) (o : AluSlotOptions) (signedExtract : Nat → Bool)
    (tag : ExtensionOpcode) (raw : Slot) (ip : Word) (index : BitVec 2) : List AluSlotOp :=
  let slot := extensionFields tag raw ip index
  slotSpec s o slot (extensionBodySpec signedExtract tag slot o) none

theorem publishedExtension (tag : ExtensionOpcode) (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) (signedExtract : Nat → Bool)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let assigned := aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (extensionFormat tag) low high index
    let actual := (cExtensionSlot s o signedExtract tag low high ip index).bind
      (publishSlot (sourceTail host abi) o exit site)
    let expected := publishSlot (expectedTail abi) o exit site
      (extensionSlotSpec s o signedExtract tag (slotBits low high index) ip index)
    (assigned → actual = expected ∧ actual.isSome = true) ∧
      (¬ assigned → actual = none) := by
  dsimp only
  constructor
  · intro encoding
    have present := (extensionDecode_complete tag low high ip index).2.mpr encoding
    have fields := extensionFields_match tag low high ip index encoding
    have flags : let d := extensionFields tag (slotBits low high index) ip index
        d.malformed = false ∧ d.illegalPlacement = false ∧ d.reservedField = false ∧
          d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have emitted :
        cExtensionSlot s o signedExtract tag low high ip index =
          some (extensionSlotSpec s o signedExtract tag (slotBits low high index) ip index) := by
      simp only [cExtensionSlot, present, if_true, fields, extensionBody_matches, extensionSlotSpec,
        slotProgram_match _ _ _ _ _ flags]
    simp only [emitted, Option.bind_some, sourceTail_matches]
    exact ⟨rfl, slotSupported _ _ _ _ _ _ _ _⟩
  · intro absent
    have invalid : (extensionDecode tag low high ip index).getLsbD 394 = false := by
      cases h : (extensionDecode tag low high ip index).getLsbD 394
      · rfl
      · exact False.elim (absent ((extensionDecode_complete tag low high ip index).2.mp h))
    simp only [cExtensionSlot, invalid, Bool.false_eq_true, if_false, Option.bind_none]
    rfl

end IA64Alu
