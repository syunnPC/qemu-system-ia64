/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Hint

open IA64Alu FullDecodeSpec FullDecodeImplementation

-- SDM Vol. 3 F16 uses y=1 for hint.f. The present decoder folds
-- those legal encodings into its NOP tag, which has the same empty body.
def fHintAssigned (low high : Word) (index : BitVec 2) : Prop :=
  let t := templateBits low
  let raw := slotBits low high index
  validTemplate t = true ∧ index < 3 ∧ ¬ (t = 4 ∨ t = 5) ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit t index = fUnit ∧
    raw.extractLsb' 37 4 = 0 ∧ raw.getLsbD 33 = false ∧
    raw.extractLsb' 27 6 = 1 ∧ raw.getLsbD 26 = true

private theorem fHintTag (raw : Slot) (ip : Word) (slot : BitVec 8)
    (major : raw.extractLsb' 37 4 = 0) (x : raw.getLsbD 33 = false)
    (x6 : raw.extractLsb' 27 6 = 1) (y : raw.getLsbD 26 = true) :
    cNOP fUnit raw ip slot = nopRecord fUnit raw ip slot (reg raw 34 2)
      ((nopImmShort raw).zeroExtend 64) false := by
  dsimp only [cNOP, pNOP, oNOP, nopRecord, nopImmShort, reg, fUnit] at *
  bv_decide

private theorem fHintWire (low high ip : Word) (index : BitVec 2)
    (admitted : fHintAssigned low high index) :
    let raw := slotBits low high index
    bundleNOP low high ip index = nopRecord fUnit raw ip (index.zeroExtend 8)
      (reg raw 34 2) ((nopImmShort raw).zeroExtend 64) false := by
  obtain ⟨valid, bound, ordinary, f, major, x, x6, y⟩ := admitted
  have template : (cTemplate low).setWidth 5 = templateBits low := by rw [bundleTemplate_matches]; simp
  have bits (n : BitVec 2) : (cSlot low high n).setWidth 41 = slotBits low high n := by
    rw [bundleSlot_matches]; simp
  dsimp only [bundleNOP, cBundle]
  rw [template, definedTemplate_matches]
  simp only [bits, slotUnit_matches, valid, bound, true_and, and_true, if_true,
    ordinary, false_and, if_false, f, fHintTag _ _ _ major x x6 y]

def expectedFHint (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) (index : BitVec 2) :
    List AluSlotOp :=
  let raw := slotBits low high index
  let wire := nopRecord fUnit raw ip (index.zeroExtend 8)
    (reg raw 34 2) ((nopImmShort raw).zeroExtend 64) false
  let i := emittedRecord wire
  let nextGroup := IA64Add.templateAddStop (templateBits low) index
  featurePrelude o i ++ expectedHintIssue o i ++ expectedNopFinish s {o with nextGroup} i false

theorem fHintViaNopPublication (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) (host : IA64HelperEmitters.Host)
    (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat)
    (admitted : fHintAssigned low high index) :
    let actual := (cNopBundle s o low high ip index).bind (publishSlot (sourceTail host abi) o exit site)
    let expected := publishSlot (expectedTail abi) o exit site (expectedFHint s o low high ip index)
    actual = expected ∧ actual.isSome = true := by
  have valid := admitted.1
  have ordinary := admitted.2.2.1
  have template : (cTemplate low).setWidth 5 = templateBits low := by rw [bundleTemplate_matches]; simp
  have paired : sourcePaired low high ip index = false := by
    simp only [sourcePaired, template, decide_eq_false ordinary, Bool.false_and]
  have stop := IA64Add.emittedStop_matches (templateBits low) index valid
  have live (r : Slot) (t : BitVec 8) :
      (nopRecord fUnit r ip t (reg r 34 2) ((nopImmShort r).zeroExtend 64) false).getLsbD 394 = true := by
    dsimp only [nopRecord]
    bv_decide
  dsimp only
  simp only [cNopBundle, fHintWire low high ip index admitted, paired, Bool.false_and, Bool.false_eq_true, if_false,
    template, stop, live, if_true, Option.bind_some, expectedFHint, hintIssue_matches,
    nopFinish_matches, featurePrelude_match, sourceTail_matches]
  apply And.intro rfl
  apply publish_append
  · apply publish_append
    · exact featurePrelude_supported _ _ _ _ _
    · exact hintIssue_supported _ _ _ _ _
  · exact expectedNopFinish_supported _ _ _ _ _ _ _ _

end IA64Hint

namespace IA64Hint

open IA64Alu FullDecodeSpec FullDecodeImplementation

-- Vol. 3, Table 4-73 requires x3=0. The converse is outside this
-- contract because the paired decoder also accepts some nonzero x3.
def xHintAssigned (low high : Word) (index : BitVec 2) : Prop :=
  let t := templateBits low
  let raw := slotBits low high 2
  (t = 4 ∨ t = 5) ∧ index = 1 ∧ raw.extractLsb' 37 4 = 0 ∧
    raw.extractLsb' 33 3 = 0 ∧ raw.extractLsb' 27 6 = 1 ∧ raw.getLsbD 26 = true

def cXHintBundle (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let t := (cTemplate low).setWidth 5
  let slot (n : BitVec 2) := (cSlot low high n).setWidth 41
  let wire := pairHINT_X t (slot 1) (slot 0) (slot 2) ip
  let paired := sourcePaired low high ip index
  let physical := if paired then 2 else index
  let nextGroup := cStop t physical
  let i := emittedRecord wire
  if wire.getLsbD 394 && paired then
    some (cFeaturePrelude o i ++ cHintIssue o i ++ cNopFinish s {o with nextGroup} i paired)
  else none

def expectedXHint (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) :
    List AluSlotOp :=
  let raw := slotBits low high 2
  let imm := ((slotBits low high 1) ++ raw.extractLsb' 36 1 ++ raw.extractLsb' 6 20).zeroExtend 64
  let wire := record xUnit raw ip 1 0 0 0 0 imm 0
  let i := emittedRecord wire
  let nextGroup := IA64Add.templateAddStop (templateBits low) 2
  featurePrelude o i ++ expectedHintIssue o i ++ expectedNopFinish s {o with nextGroup} i true

theorem xHintForwardPublication (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) (host : IA64HelperEmitters.Host)
    (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat)
    (admitted : xHintAssigned low high index) :
    let actual := (cXHintBundle s o low high ip index).bind (publishSlot (sourceTail host abi) o exit site)
    let expected := publishSlot (expectedTail abi) o exit site (expectedXHint s o low high ip)
    actual = expected ∧ actual.isSome = true := by
  obtain ⟨mlx, rfl, form⟩ := admitted
  have template : (cTemplate low).setWidth 5 = templateBits low := by rw [bundleTemplate_matches]; simp
  have bits (n : BitVec 2) : (cSlot low high n).setWidth 41 = slotBits low high n := by
    rw [bundleSlot_matches]; simp
  have legal : validTemplate (templateBits low) = true := by
    rcases mlx with t | t <;> rw [t] <;> rfl
  have skip := HINT_X_skips _ (slotBits low high 1) (slotBits low high 0) (slotBits low high 2) ip mlx form
  have paired : sourcePaired low high ip 1 = true := by
    simp only [sourcePaired, template, bits, mlx, skip, decide_true, beq_self_eq_true, Bool.and_self]
  have stop := IA64Add.emittedStop_matches (templateBits low) 2 legal
  have chosen := pairHINT_X_matches _ (slotBits low high 1) (slotBits low high 0)
    (slotBits low high 2) ip mlx form.2.1
  have valid (r : Slot) (imm : Word) :
      (record xUnit r ip 1 0 0 0 0 imm 0).getLsbD 394 = true := by
    dsimp only [record]
    bv_decide
  dsimp only
  simp only [cXHintBundle, template, bits, paired, if_true, stop, chosen, mlx,
    form.1, form.2.1, form.2.2.1, form.2.2.2, true_and, valid, Bool.and_self, if_true,
    Option.bind_some, expectedXHint, longImmediate, hintIssue_matches, nopFinish_matches,
    featurePrelude_match, sourceTail_matches]
  apply And.intro rfl
  apply publish_append
  · apply publish_append
    · exact featurePrelude_supported _ _ _ _ _
    · exact hintIssue_supported _ _ _ _ _
  · exact expectedNopFinish_supported _ _ _ _ _ _ _ _

end IA64Hint
