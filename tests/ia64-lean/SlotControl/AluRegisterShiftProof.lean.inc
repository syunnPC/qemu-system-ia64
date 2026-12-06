/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

private theorem registerShiftValue_matches (tag : RegisterShiftOpcode) (caps : ValueCapabilities)
    (dst count src : ValueArgument) :
    cRegisterShiftOps (cRegisterShift tag) caps dst count src =
      registerShiftValueSpec caps tag dst count src := by
  cases tag <;> simp [cRegisterShift, cRegisterShiftOps, registerShiftValueSpec, shiftWithZero, irValue_match]

private theorem registerShiftFields_match (tag : RegisterShiftOpcode) (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (registerShiftFormat tag) low high index) :
    emittedRecord (registerShiftDecode tag low high ip index) =
      registerShiftFields tag (slotBits low high index) ip index := by
  rw [(registerShiftDecode_complete tag low high ip index).1]
  obtain ⟨valid, range, unit, bits⟩ := encoding
  simp only [aBundle, if_pos (And.intro valid range), aOpcode, if_pos (And.intro unit bits),
    registerShiftFields]
  have iUnitSelected : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits low) index = iUnit := by
    cases tag <;> exact unit
  rw [iUnitSelected]

private def cRegisterShiftBody (policy : ValueCapabilities)
    (tag : RegisterShiftOpcode) (slot : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if slot.dst = 0 then [] else
    cRegisterShiftOps (cRegisterShift tag) policy (.gr slot.dst) (grInput slot.r2) (grInput slot.r3)
  value ++ List.flatMap (cIrValue policy ∘ bindNaTOp)
    (cOrdinaryPackedNaT (.binary .optimized .left .right) slot.dst slot.r2 slot.r3
      o.masksClear o.masksSet o.masksDirty)

private def registerShiftBodySpec (tag : RegisterShiftOpcode)
    (slot : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if slot.dst = 0 then [] else
    registerShiftValueSpec o.valueCaps tag (.gr slot.dst) (grInput slot.r2) (grInput slot.r3)
  value ++ List.flatMap (irValueSpec o.valueCaps ∘ bindNaTOp)
    (ordinaryPackedNaTSpec (.binary .optimized .left .right) slot.dst slot.r2 slot.r3
      o.masksClear o.masksSet o.masksDirty)

private theorem registerShiftBody_matches (tag : RegisterShiftOpcode)
    (slot : IA64Tcg.Slot) (o : AluSlotOptions) :
    cRegisterShiftBody o.valueCaps tag slot o = registerShiftBodySpec tag slot o := by
  have wrappers : cIrValue o.valueCaps = irValueSpec o.valueCaps := funext (irValue_match o.valueCaps)
  simp only [cRegisterShiftBody, registerShiftBodySpec, registerShiftValue_matches, wrappers, packedOrdinary_match]

def cRegisterShiftSlot (s : IA64Slot.State) (o : AluSlotOptions)
    (tag : RegisterShiftOpcode) (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let wire := registerShiftDecode tag low high ip index
  if wire.getLsbD 394 then
    let slot := emittedRecord wire
    some (cSlotProgram s o slot (cRegisterShiftBody o.valueCaps tag slot o) none)
  else none

def registerShiftSlotSpec (s : IA64Slot.State) (o : AluSlotOptions)
    (tag : RegisterShiftOpcode) (raw : Slot) (ip : Word) (index : BitVec 2) : List AluSlotOp :=
  let slot := registerShiftFields tag raw ip index
  slotSpec s o slot (registerShiftBodySpec tag slot o) none

theorem publishedRegisterShift (tag : RegisterShiftOpcode) (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let assigned := aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (registerShiftFormat tag) low high index
    let actual := (cRegisterShiftSlot s o tag low high ip index).bind
      (publishSlot (sourceTail host abi) o exit site)
    let expected := publishSlot (expectedTail abi) o exit site
      (registerShiftSlotSpec s o tag (slotBits low high index) ip index)
    (assigned → actual = expected ∧ actual.isSome = true) ∧
      (¬ assigned → actual = none) := by
  dsimp only
  constructor
  · intro encoding
    have present := (registerShiftDecode_complete tag low high ip index).2.mpr encoding
    have fields := registerShiftFields_match tag low high ip index encoding
    have flags : let d := registerShiftFields tag (slotBits low high index) ip index
        d.malformed = false ∧ d.illegalPlacement = false ∧ d.reservedField = false ∧
          d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have emitted :
        cRegisterShiftSlot s o tag low high ip index =
          some (registerShiftSlotSpec s o tag (slotBits low high index) ip index) := by
      simp only [cRegisterShiftSlot, present, if_true, fields, registerShiftBody_matches, registerShiftSlotSpec,
        slotProgram_match _ _ _ _ _ flags]
    simp only [emitted, Option.bind_some, sourceTail_matches]
    exact ⟨rfl, slotSupported _ _ _ _ _ _ _ _⟩
  · intro absent
    have invalid : (registerShiftDecode tag low high ip index).getLsbD 394 = false := by
      cases h : (registerShiftDecode tag low high ip index).getLsbD 394
      · rfl
      · exact False.elim (absent ((registerShiftDecode_complete tag low high ip index).2.mp h))
    simp only [cRegisterShiftSlot, invalid, Bool.false_eq_true, if_false, Option.bind_none]
    rfl

end IA64Alu
