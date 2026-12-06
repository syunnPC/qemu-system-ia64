/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64DepImm

open FullDecodeSpec FullDecodeImplementation IA64Alu
open IA64GenericTail (Abi ExitOptions)

def form : Form := .iBitfield .i14

private theorem i14Assigned (unit : UnitCode) (raw : Slot) (address : Word) (slot : BitVec 8)
    (i : formUnit mUnit iUnit bUnit fUnit form unit raw)
    (encoding : aEncoding form raw) (admitted : raw.getLsbD 13 = false) :
    cDEP_IMM unit raw address slot = aRecord form unit raw address slot := by
  dsimp only [cDEP_IMM, pDEP_IMM, oDEP_IMM, form, formUnit, aEncoding, aRecord, aRecordTail,
    iBitfieldEncoding, bitfieldImm, packBitfield, aR1, aR2, aR3, aPred, aUnc, aPredUpdate,
    aImm, aCheckFp, aClearP2, aStatusField, aFpPrecision, aQualifier, aBranchRegister, reg,
    memAcquire, memRelease, fpLoadAttributes, updateByRegister, updateByImmediate, iUnit] at *
  bv_decide

theorem assigned (low high address : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit form low high index)
    (admitted : (slotBits low high index).getLsbD 13 = false) :
    bundleDEP_IMM low high address index =
      aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit form low high address index := by
  have template_eq : (cTemplate low).setWidth 5 = templateBits low := by
    rw [bundleTemplate_matches]
    simp
  have slot_eq (n : BitVec 2) : (cSlot low high n).setWidth 41 = slotBits low high n := by
    rw [bundleSlot_matches]
    simp
  have slot1 : ¬((templateBits low = 4 ∨ templateBits low = 5) ∧ index = 1) :=
    fun h => noOrdinaryInPair form (templateBits low) index _ h.1 (.inl h.2) encoding.2.2.1
  have slot2 : ¬((templateBits low = 4 ∨ templateBits low = 5) ∧ index = 2 ∧
      cPairSkip (templateBits low) (slotBits low high 1) (slotBits low high 0)
        (slotBits low high 2) address = true) :=
    fun h => noOrdinaryInPair form (templateBits low) index _ h.1 (.inr h.2.1) encoding.2.2.1
  simp only [bundleDEP_IMM, cBundle, aBundle, template_eq, definedTemplate_matches, slot_eq,
    slotUnit_matches, if_pos (And.intro encoding.1 encoding.2.1), if_neg slot1, if_neg slot2]
  rw [aOpcode, if_pos encoding.2.2]
  exact i14Assigned _ _ _ _ encoding.2.2.1 encoding.2.2.2 admitted

private def cValue (caps : ValueCapabilities) (dst src : ValueArgument) (imm : Word) : List IrValueInsn :=
  let pos := imm &&& 63#64
  let len := (imm >>> 6#64) &&& 127#64
  let fill := (imm >>> 13#64) &&& 1#64
  let mask := IA64Integer.sourceDepositMask pos len
  let partialValue := ValueArgument.temporary 0
  let tcgMask := ValueArgument.temporary 1
  cIrValue caps (.movi, [tcgMask, .immediate (~~~mask)]) ++
    [⟨.and, [partialValue, src, tcgMask]⟩] ++
    if fill = 0 then [⟨.mov, [dst, partialValue]⟩] else
      cIrValue caps (.movi, [tcgMask, .immediate mask]) ++ [⟨.or, [dst, partialValue, tcgMask]⟩]

private def valueSpec (dst src : ValueArgument) (imm : Word) : List IrValueInsn :=
  let mask := depositZeroMask (fieldPosition imm) (depositZeroLength imm)
  let partialValue := ValueArgument.temporary 0
  let tcgMask := ValueArgument.temporary 1
  [⟨.mov, [tcgMask, .constant (~~~mask)]⟩, ⟨.and, [partialValue, src, tcgMask]⟩] ++
    if imm.getLsbD 13 then [⟨.mov, [tcgMask, .constant mask]⟩, ⟨.or, [dst, partialValue, tcgMask]⟩]
    else [⟨.mov, [dst, partialValue]⟩]

private theorem value_matches (caps : ValueCapabilities) (dst src : ValueArgument) (imm : Word) :
    cValue caps dst src imm = valueSpec dst src imm := by
  have fill : ((imm >>> 13#64) &&& 1#64 = 0) ↔ imm.getLsbD 13 = false := by bv_decide
  have len : (imm >>> 6#64) &&& 127#64 = depositZeroLength imm := depositZeroLength_matches imm
  simp only [cValue, valueSpec, fieldPosition_matches, len, depositZeroMask_matches, irValue_match,
    irValueSpec, moveSpec, fill]
  cases imm.getLsbD 13 <;> rfl

private def cBody (o : AluSlotOptions) (d : IA64Tcg.Slot) : List IrValueInsn :=
  (if d.dst = 0 then [] else cValue o.valueCaps (.gr d.dst) (grInput d.r3) d.imm) ++
    List.flatMap (cIrValue o.valueCaps ∘ bindNaTOp)
      (cOrdinaryPackedNaT (.unary .optimized .right) d.dst d.r2 d.r3 o.masksClear o.masksSet o.masksDirty)

private def bodySpec (o : AluSlotOptions) (d : IA64Tcg.Slot) : List IrValueInsn :=
  (if d.dst = 0 then [] else valueSpec (.gr d.dst) (grInput d.r3) d.imm) ++
    List.flatMap (irValueSpec o.valueCaps ∘ bindNaTOp)
      (ordinaryPackedNaTSpec (.unary .optimized .right) d.dst d.r2 d.r3 o.masksClear o.masksSet o.masksDirty)

private theorem body_matches (o : AluSlotOptions) (d : IA64Tcg.Slot) : cBody o d = bodySpec o d := by
  have wrappers : cIrValue o.valueCaps = irValueSpec o.valueCaps := funext (irValue_match o.valueCaps)
  simp only [cBody, bodySpec, value_matches, wrappers, packedOrdinary_match]

def cPublished (s : IA64Slot.State) (o : AluSlotOptions) (host : IA64HelperEmitters.Host)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (low high ip : Word) (index : BitVec 2) :
    Option (List PublishedAluOp) :=
  let wire := bundleDEP_IMM low high ip index
  let d := emittedRecord wire
  if wire.getLsbD 394 then publishSlot (sourceTail host abi) o exit site (cSlotProgram s o d (cBody o d) none)
  else none

def expectedPublished (s : IA64Slot.State) (o : AluSlotOptions) (abi : Abi)
    (exit : ExitOptions) (site : Nat) (low high ip : Word) (index : BitVec 2) :
    Option (List PublishedAluOp) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit form low high ip index
  let d := emittedRecord wire
  publishSlot (expectedTail abi) o exit site (slotSpec s o d (bodySpec o d) none)

theorem publication (s : IA64Slot.State) (o : AluSlotOptions) (host : IA64HelperEmitters.Host)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit form low high index)
    (admitted : (slotBits low high index).getLsbD 13 = false) :
    cPublished s o host abi exit site low high ip index = expectedPublished s o abi exit site low high ip index ∧
      (cPublished s o host abi exit site low high ip index).isSome = true := by
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit form low high ip index
  let d := emittedRecord wire
  have mark := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit form low high ip index).mpr encoding
  have flags : d.malformed = false ∧ d.illegalPlacement = false ∧
      d.reservedField = false ∧ d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
  have same : cPublished s o host abi exit site low high ip index =
      expectedPublished s o abi exit site low high ip index := by
    simp only [cPublished, expectedPublished, assigned _ _ _ _ encoding admitted, mark,
      if_true, sourceTail_matches, body_matches]
    change publishSlot (expectedTail abi) o exit site (cSlotProgram s o d (bodySpec o d) none) =
      publishSlot (expectedTail abi) o exit site (slotSpec s o d (bodySpec o d) none)
    rw [slotProgram_match s o d _ none flags]
  refine ⟨same, ?_⟩
  rw [same]
  exact slotSupported _ _ _ _ _ _ _ _

end IA64DepImm
