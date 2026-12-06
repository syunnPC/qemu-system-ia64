/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

theorem populationWrapper_matches (host : IA64HelperEmitters.Host) :
    cPopulationWrapper host = IA64HelperEmitters.expected populationHelper := by
  cases host <;> decide

private theorem populationValues_match (cap : Bool) (dst src : ValueArgument) :
    cPopulationOps cap dst src = populationValueSpec cap dst src := by
  cases cap <;> rfl

private theorem populationFields_match (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      populationFormat low high index) :
    emittedRecord (bundlePOPCNT low high ip index) = populationFields (slotBits low high index) ip index := by
  rw [(POPCNT_complete low high ip index).1]
  change emittedRecord (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    populationFormat low high ip index) = _
  obtain ⟨valid, range, unit, bits⟩ := encoding
  have iUnitSelected : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits low) index = iUnit := unit
  simp only [aBundle, if_pos (And.intro valid range), aOpcode, if_pos (And.intro unit bits),
    populationFields]
  rw [iUnitSelected]

private def cPopulationBody (cap : Bool) (i : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if i.dst = 0 then [] else cPopulationOps cap (.gr i.dst) (grInput i.r3)
  value ++ List.flatMap (cIrValue o.valueCaps ∘ bindNaTOp)
    (cOrdinaryPackedNaT (.unary .optimized .right) i.dst i.r2 i.r3 o.masksClear o.masksSet o.masksDirty)

private def populationBodySpec (cap : Bool) (i : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if i.dst = 0 then [] else populationValueSpec cap (.gr i.dst) (grInput i.r3)
  value ++ List.flatMap (irValueSpec o.valueCaps ∘ bindNaTOp)
    (ordinaryPackedNaTSpec (.unary .optimized .right) i.dst i.r2 i.r3 o.masksClear o.masksSet o.masksDirty)

private theorem populationBody_matches (cap : Bool) (i : IA64Tcg.Slot) (o : AluSlotOptions) :
    cPopulationBody cap i o = populationBodySpec cap i o := by
  have wrappers : cIrValue o.valueCaps = irValueSpec o.valueCaps := funext (irValue_match o.valueCaps)
  simp only [cPopulationBody, populationBodySpec, populationValues_match, wrappers, packedOrdinary_match]

def cPopulationSlot (s : IA64Slot.State) (o : AluSlotOptions) (cap : Bool)
    (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let wire := bundlePOPCNT low high ip index
  if wire.getLsbD 394 then
    let slot := emittedRecord wire
    some (cSlotProgram s o slot (cPopulationBody cap slot o) none)
  else none

def populationSlotSpec (s : IA64Slot.State) (o : AluSlotOptions) (cap : Bool)
    (raw : Slot) (ip : Word) (index : BitVec 2) : List AluSlotOp :=
  let slot := populationFields raw ip index
  slotSpec s o slot (populationBodySpec cap slot o) none

theorem publish_POPCNT (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) (cap : Bool)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let assigned := aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit populationFormat low high index
    let actual := (cPopulationSlot s o cap low high ip index).bind (publishSlot (sourceTail host abi) o exit site)
    let expected := publishSlot (expectedTail abi) o exit site (populationSlotSpec s o cap (slotBits low high index) ip index)
    ((assigned → actual = expected ∧ actual.isSome = true) ∧ (¬ assigned → actual = none)) ∧
      cPopulationWrapper host = IA64HelperEmitters.expected populationHelper := by
  dsimp only
  refine ⟨⟨?_, ?_⟩, populationWrapper_matches host⟩
  · intro encoding
    have present := (POPCNT_complete low high ip index).2.mpr encoding
    have fields := populationFields_match low high ip index encoding
    have flags : let d := populationFields (slotBits low high index) ip index
        d.malformed = false ∧ d.illegalPlacement = false ∧
        d.reservedField = false ∧ d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have emitted :
        cPopulationSlot s o cap low high ip index =
          some (populationSlotSpec s o cap (slotBits low high index) ip index) := by
      simp only [cPopulationSlot, present, if_true, fields, populationBody_matches, populationSlotSpec,
        slotProgram_match _ _ _ _ _ flags]
    simp only [emitted, Option.bind_some, sourceTail_matches]
    exact ⟨rfl, slotSupported _ _ _ _ _ _ _ _⟩
  · intro absent
    have invalid : (bundlePOPCNT low high ip index).getLsbD 394 = false := by
      cases h : (bundlePOPCNT low high ip index).getLsbD 394
      · rfl
      · exact False.elim (absent ((POPCNT_complete low high ip index).2.mp h))
    simp only [cPopulationSlot, invalid, Bool.false_eq_true, if_false, Option.bind_none]
    rfl

end IA64Alu
