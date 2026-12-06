/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

private theorem multiplyWordValue_matches (tag : MultiplyWordOpcode) (caps : ValueCapabilities)
    (dst left right : ValueArgument) :
    cMultiplyWordOps tag caps dst left right = multiplyWordSpec tag caps dst left right := by
  cases tag <;> simp [cMultiplyWordOps, multiplyWordSpec, irValue_match]

private theorem multiplyWordFields_match (tag : MultiplyWordOpcode) (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (multiplyWordFormat tag) low high index) :
    emittedRecord (multiplyWordDecode tag low high ip index) =
      multiplyWordFields tag (slotBits low high index) ip index := by
  rw [(multiplyWordDecode_complete tag low high ip index).1]
  obtain ⟨valid, range, unit, bits⟩ := encoding
  simp only [aBundle, if_pos (And.intro valid range), aOpcode, if_pos (And.intro unit bits),
    multiplyWordFields]
  have iUnitSelected : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits low) index = iUnit := by
    cases tag <;> exact unit
  rw [iUnitSelected]

private def cMultiplyWordBody (policy : ValueCapabilities)
    (tag : MultiplyWordOpcode) (slot : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if slot.dst = 0 then [] else
    cMultiplyWordOps tag policy (.gr slot.dst) (grInput slot.r2) (grInput slot.r3)
  value ++ List.flatMap (cIrValue policy ∘ bindNaTOp)
    (cOrdinaryPackedNaT (.binary .optimized .left .right) slot.dst slot.r2 slot.r3
      o.masksClear o.masksSet o.masksDirty)

private def multiplyWordBodySpec (tag : MultiplyWordOpcode)
    (slot : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if slot.dst = 0 then [] else
    multiplyWordSpec tag o.valueCaps (.gr slot.dst) (grInput slot.r2) (grInput slot.r3)
  value ++ List.flatMap (irValueSpec o.valueCaps ∘ bindNaTOp)
    (ordinaryPackedNaTSpec (.binary .optimized .left .right) slot.dst slot.r2 slot.r3
      o.masksClear o.masksSet o.masksDirty)

private theorem multiplyWordBody_matches (tag : MultiplyWordOpcode)
    (slot : IA64Tcg.Slot) (o : AluSlotOptions) :
    cMultiplyWordBody o.valueCaps tag slot o = multiplyWordBodySpec tag slot o := by
  have wrappers : cIrValue o.valueCaps = irValueSpec o.valueCaps := funext (irValue_match o.valueCaps)
  simp only [cMultiplyWordBody, multiplyWordBodySpec, multiplyWordValue_matches, wrappers, packedOrdinary_match]

def cMultiplyWordSlot (s : IA64Slot.State) (o : AluSlotOptions) (cpuid : Word)
    (tag : MultiplyWordOpcode) (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let wire := multiplyWordDecode tag low high ip index
  if wire.getLsbD 394 then
    let slot := emittedRecord wire
    some (if cX2Reject cpuid true then cUnsupportedX2 s o slot
      else cSlotProgram s o slot (cMultiplyWordBody o.valueCaps tag slot o) none)
  else none

def multiplyWordSlotSpec (s : IA64Slot.State) (o : AluSlotOptions) (cpuid : Word)
    (tag : MultiplyWordOpcode) (raw : Slot) (ip : Word) (index : BitVec 2) : List AluSlotOp :=
  let slot := multiplyWordFields tag raw ip index
  if integerUnsupported .x2 cpuid true then unavailableFeatureSpec s o slot
  else slotSpec s o slot (multiplyWordBodySpec tag slot o) none

theorem publishedMultiplyWord (tag : MultiplyWordOpcode) (s : IA64Slot.State) (o : AluSlotOptions)
    (cpuid : Word)
    (low high ip : Word) (index : BitVec 2)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let assigned := aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (multiplyWordFormat tag) low high index
    let actual := (cMultiplyWordSlot s o cpuid tag low high ip index).bind
      (publishSlot (sourceTail host abi) o exit site)
    let expected := publishSlot (expectedTail abi) o exit site
      (multiplyWordSlotSpec s o cpuid tag (slotBits low high index) ip index)
    (assigned → actual = expected ∧ actual.isSome = true) ∧
      (¬ assigned → actual = none) := by
  dsimp only
  constructor
  · intro encoding
    have present := (multiplyWordDecode_complete tag low high ip index).2.mpr encoding
    have fields := multiplyWordFields_match tag low high ip index encoding
    have flags : let d := multiplyWordFields tag (slotBits low high index) ip index
        d.malformed = false ∧ d.illegalPlacement = false ∧ d.reservedField = false ∧
          d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have emitted :
        cMultiplyWordSlot s o cpuid tag low high ip index =
          some (multiplyWordSlotSpec s o cpuid tag (slotBits low high index) ip index) := by
      simp only [cMultiplyWordSlot, present, if_true, fields, multiplyWordBody_matches, multiplyWordSlotSpec,
        slotProgram_match _ _ _ _ _ flags, x2Reject_matches]
      split <;> simp only [cUnsupportedX2, unavailableFeature_matches]
    simp only [emitted, Option.bind_some, sourceTail_matches]
    refine ⟨rfl, ?_⟩
    unfold multiplyWordSlotSpec
    split
    · exact unavailableFeature_supported _ _ _ _ _ _
    · exact slotSupported _ _ _ _ _ _ _ _
  · intro absent
    have invalid : (multiplyWordDecode tag low high ip index).getLsbD 394 = false := by
      cases h : (multiplyWordDecode tag low high ip index).getLsbD 394
      · rfl
      · exact False.elim (absent ((multiplyWordDecode_complete tag low high ip index).2.mp h))
    simp only [cMultiplyWordSlot, invalid, Bool.false_eq_true, if_false, Option.bind_none]
    rfl

end IA64Alu
