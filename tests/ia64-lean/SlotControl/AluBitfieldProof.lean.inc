/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

open IA64Integer (sourceLowMask sourceEffectiveLen sourceDepositMask)

private theorem fieldPosition_matches (packed : Word) : packed &&& 63#64 = fieldPosition packed := by
  simp only [fieldPosition]
  bv_decide

private theorem extractLength_matches (packed : Word) : packed >>> (6 : Nat) = extractLength packed := by
  change packed >>> 6#64 = _
  simp only [extractLength]
  bv_decide

private theorem depositZeroLength_matches (packed : Word) :
    (packed >>> (6 : Nat)) &&& 127 = depositZeroLength packed := by
  change (packed >>> 6#64) &&& 127#64 = _
  simp only [depositZeroLength]
  bv_decide

private theorem depositLength_matches (packed : Word) :
    (packed >>> (6 : Nat)) &&& 63 = depositLength packed := by
  change (packed >>> 6#64) &&& 63#64 = _
  simp only [depositLength]
  bv_decide

private theorem immediateField_matches (packed : Word) :
    ((packed >>> (13 : Nat)) &&& 255#64).extractLsb' 0 8 = packed.extractLsb' 13 8 := by
  change ((packed >>> 13#64) &&& 255#64).extractLsb' 0 8 = _
  bv_decide

private theorem lowField_matches (len : Word) : sourceLowMask len = lowField len := by
  simp only [sourceLowMask, lowField]
  bv_decide

private theorem clippedPosition (packed : Word) :
    fieldPosition packed &&& 63#64 = fieldPosition packed := by
  simp only [fieldPosition]
  bv_decide

private theorem effectiveLength_matches (packed len : Word) :
    sourceEffectiveLen (fieldPosition packed) len = fitField (fieldPosition packed) len := by
  simp only [sourceEffectiveLen, clippedPosition, fitField, fieldPosition]
  bv_decide

private theorem depositZeroMask_matches (packed len : Word) :
    sourceDepositMask (fieldPosition packed) len = depositZeroMask (fieldPosition packed) len := by
  rw [sourceDepositMask, clippedPosition, effectiveLength_matches, lowField_matches]
  rfl

private theorem bitfieldValue_matches (tag : BitfieldOpcode) (caps : ValueCapabilities)
    (dst left right : ValueArgument) (bits : Word) :
    cBitfieldValue caps tag dst left right bits = bitfieldValueSpec caps tag dst left right bits := by
  have fieldZero : extractLength bits &&& 127#64 = depositZeroLength bits := by
    rw [← extractLength_matches]
    exact depositZeroLength_matches bits
  have fieldDep : extractLength bits &&& 63#64 = depositLength bits := by
    rw [← extractLength_matches]
    exact depositLength_matches bits
  cases tag <;>
    simp only [cBitfieldValue, bitfieldValueSpec, cGenImm, cMoveImm, cEmitBinary,
      genericImm, genericConstant, genericBinary, irValue_match, fieldPosition_matches,
      extractLength_matches, depositZeroLength_matches, depositLength_matches, immediateField_matches,
      lowField_matches, effectiveLength_matches, depositZeroMask_matches, fieldZero, fieldDep]
  all_goals (try split) <;> (try split) <;> simp_all [irValueSpec, zeroFold]

private theorem bitfieldFields_match (tag : BitfieldOpcode) (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (bitfieldFormat tag) low high index) :
    emittedRecord (bitfieldDecode tag low high ip index) =
      bitfieldFields tag (slotBits low high index) ip index := by
  rw [(bitfieldDecode_complete tag low high ip index).1]
  obtain ⟨valid, range, unit, bits⟩ := encoding
  simp only [aBundle, if_pos (And.intro valid range), aOpcode, if_pos (And.intro unit bits),
    bitfieldFields]
  have iUnitSelected : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits low) index = iUnit := by
    cases tag <;> exact unit
  rw [iUnitSelected]

private def bitfieldNaT : BitfieldOpcode → NatTransfer
  | .SHRP_IMM | .DEP => .binary .optimized .left .right
  | .DEPZ => .unary .optimized .left
  | _ => .unary .optimized .right

private def cBitfieldNaT (tag : BitfieldOpcode) (i : IA64Tcg.Slot)
    (o : AluSlotOptions) : List PackedNaTOp :=
  if tag = .DEPZ_IMM then
    cPackedConstant false (cPackedNaTFact o.masksClear o.masksSet i.dst) i.dst o.masksDirty
  else
    cOrdinaryPackedNaT (bitfieldNaT tag) i.dst i.r2 i.r3 o.masksClear o.masksSet o.masksDirty

private def bitfieldNaTSpec (tag : BitfieldOpcode) (i : IA64Tcg.Slot)
    (o : AluSlotOptions) : List PackedNaTOp :=
  match tag with
  | .DEPZ_IMM =>
    packedClearSetSpec false (packedNaTFactSpec o.masksClear o.masksSet i.dst) i.dst o.masksDirty
  | _ =>
    ordinaryPackedNaTSpec (bitfieldNaT tag) i.dst i.r2 i.r3 o.masksClear o.masksSet o.masksDirty

private theorem bitfieldNaT_matches (tag : BitfieldOpcode) (i : IA64Tcg.Slot) (o : AluSlotOptions) :
    cBitfieldNaT tag i o = bitfieldNaTSpec tag i o := by
  cases tag <;> simp [cBitfieldNaT, bitfieldNaTSpec, packedNaTFact_match, packedConstant,
    packedOrdinary_match]

private def cBitfieldBody (policy : ValueCapabilities)
    (tag : BitfieldOpcode) (i : IA64Tcg.Slot) (o : AluSlotOptions) : List IrValueInsn :=
  let value := if i.dst = 0 then [] else
    cBitfieldValue policy tag (.gr i.dst) (grInput i.r2) (grInput i.r3) i.imm
  value ++ List.flatMap (cIrValue policy ∘ bindNaTOp) (cBitfieldNaT tag i o)

private def bitfieldBodySpec (tag : BitfieldOpcode) (i : IA64Tcg.Slot)
    (o : AluSlotOptions) : List IrValueInsn :=
  let value := if i.dst = 0 then [] else
    bitfieldValueSpec o.valueCaps tag (.gr i.dst) (grInput i.r2) (grInput i.r3) i.imm
  value ++ List.flatMap (irValueSpec o.valueCaps ∘ bindNaTOp) (bitfieldNaTSpec tag i o)

private theorem bitfieldBody_matches (tag : BitfieldOpcode) (i : IA64Tcg.Slot) (o : AluSlotOptions) :
    cBitfieldBody o.valueCaps tag i o = bitfieldBodySpec tag i o := by
  have wrappers : cIrValue o.valueCaps = irValueSpec o.valueCaps := funext (irValue_match o.valueCaps)
  simp only [cBitfieldBody, bitfieldBodySpec, bitfieldValue_matches, wrappers, bitfieldNaT_matches]

def cBitfieldSlot (s : IA64Slot.State) (o : AluSlotOptions)
    (tag : BitfieldOpcode) (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let wire := bitfieldDecode tag low high ip index
  if wire.getLsbD 394 then
    let slot := emittedRecord wire
    some (cSlotProgram s o slot (cBitfieldBody o.valueCaps tag slot o) none)
  else none

def bitfieldSlotSpec (s : IA64Slot.State) (o : AluSlotOptions)
    (tag : BitfieldOpcode) (raw : Slot) (ip : Word) (index : BitVec 2) : List AluSlotOp :=
  let slot := bitfieldFields tag raw ip index
  slotSpec s o slot (bitfieldBodySpec tag slot o) none

theorem publishedBitfield (tag : BitfieldOpcode) (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let assigned := aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (bitfieldFormat tag) low high index
    let actual := (cBitfieldSlot s o tag low high ip index).bind
      (publishSlot (sourceTail host abi) o exit site)
    let expected := publishSlot (expectedTail abi) o exit site
      (bitfieldSlotSpec s o tag (slotBits low high index) ip index)
    (assigned → actual = expected ∧ actual.isSome = true) ∧
      (¬ assigned → actual = none) := by
  dsimp only
  constructor
  · intro encoding
    have present := (bitfieldDecode_complete tag low high ip index).2.mpr encoding
    have fields := bitfieldFields_match tag low high ip index encoding
    have flags : let d := bitfieldFields tag (slotBits low high index) ip index
        d.malformed = false ∧ d.illegalPlacement = false ∧ d.reservedField = false ∧
          d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have emitted :
        cBitfieldSlot s o tag low high ip index =
          some (bitfieldSlotSpec s o tag (slotBits low high index) ip index) := by
      simp only [cBitfieldSlot, present, if_true, fields, bitfieldBody_matches, bitfieldSlotSpec,
        slotProgram_match _ _ _ _ _ flags]
    simp only [emitted, Option.bind_some, sourceTail_matches]
    exact ⟨rfl, slotSupported _ _ _ _ _ _ _ _⟩
  · intro absent
    have invalid : (bitfieldDecode tag low high ip index).getLsbD 394 = false := by
      cases h : (bitfieldDecode tag low high ip index).getLsbD 394
      · rfl
      · exact False.elim (absent ((bitfieldDecode_complete tag low high ip index).2.mp h))
    simp only [cBitfieldSlot, invalid, Bool.false_eq_true, if_false, Option.bind_none]
    rfl

end IA64Alu
