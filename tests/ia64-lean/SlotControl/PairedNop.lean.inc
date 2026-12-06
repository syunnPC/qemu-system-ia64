/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Hint

open IA64Alu FullDecodeSpec FullDecodeImplementation

private def sourcePaired (low high ip : Word) (index : BitVec 2) : Bool :=
  let code := (cTemplate low).setWidth 5
  let slot (n : BitVec 2) := (cSlot low high n).setWidth 41
  decide (code = 4 ∨ code = 5) && (index == 1 && cPairSkip code (slot 1) (slot 0) (slot 2) ip)

private def expectedPaired (low : Word) (index : BitVec 2) : Bool :=
  decide ((templateBits low = 4 ∨ templateBits low = 5) ∧ index = 1)

private theorem nopPaired_matches (low high ip : Word) (index : BitVec 2)
    (admitted : nopBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit low high index) :
    sourcePaired low high ip index = expectedPaired low index := by
  have temp : (cTemplate low).setWidth 5 = templateBits low := by rw [bundleTemplate_matches]; simp
  have bits (n : BitVec 2) : (cSlot low high n).setWidth 41 = slotBits low high n := by
    rw [bundleSlot_matches]; simp
  by_cases one : index = 1
  · subst index
    by_cases mlx : templateBits low = 4 ∨ templateBits low = 5
    · have valid : validTemplate (templateBits low) = true := by
        rcases mlx with h | h <;> rw [h] <;> rfl
      have legal : validTemplate (templateBits low) = true ∧ (1 : BitVec 2) < 3 := ⟨valid, by decide⟩
      have paired : (templateBits low = 4 ∨ templateBits low = 5) ∧ (1 : BitVec 2) = 1 := ⟨mlx, rfl⟩
      have chosen : longNop (slotBits low high 2) = true := by
        unfold nopBundleEncoding nopBundleSpec at admitted
        simp only [if_pos legal, if_pos paired] at admitted
        cases useNop : longNop (slotBits low high 2) <;> simp_all
      have skip := FullDecodeImplementation.nopPaired_skips (templateBits low)
        (slotBits low high 1) (slotBits low high 0) (slotBits low high 2) ip mlx chosen
      simp only [sourcePaired, expectedPaired, temp, bits, skip, mlx, decide_true, Bool.true_and,
        Bool.and_true, beq_self_eq_true, and_true]
    · simp only [sourcePaired, expectedPaired, temp, mlx, decide_false, Bool.false_and, false_and]
  · have notPair : ¬((templateBits low = 4 ∨ templateBits low = 5) ∧ index = 1) :=
      fun h => one h.2
    simp only [sourcePaired, expectedPaired, beq_eq_false_iff_ne.mpr one, notPair,
      Bool.false_and, Bool.and_false, decide_false]

private def cNopFinish (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (paired : Bool) : List AluSlotOp :=
  let slot := IA64Add.realSlot i.ri
  let previous := some (BitVec.ofNat 64 i.ri.val)
  let next := if paired && slot.number == 1 then 0 else cSuccessSlot slot
  [.control (IA64Slot.emitSuccess o.knownIC o.recordIIPA o.trackSuppression i.ip),
   .control (IA64Slot.emitNative s false o.dynamicTrap o.singleStep o.virtual
     o.vaImplemented o.paImplemented i.ip slot paired),
   .control (IA64Slot.emitAdvance previous i.ip slot paired)] ++
  (if o.trackSuppression then [.saveGroup o.nextGroup, .saveFaultSlot next, .lookupOrExit o.irqDeferred] else [])

private def pairedAdvance (previous : Option Word) (ip : Word) (slot : IA64Slot.Slot)
    (paired : Bool) : IA64Slot.Effect :=
  let next := IA64Slot.SDM.successor ip slot paired
  let ri := riShape previous next.slot
  if slot = .third ∨ (slot = .second ∧ paired) then .sequence ri (.write .ip (.literal next.bundle))
  else ri

private def pairedTrap (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (paired : Bool) : IA64Slot.Effect :=
  if o.dynamicTrap || o.singleStep || !(if o.virtual then o.vaImplemented else o.paImplemented) then
    .native (IA64Slot.SDM.trapPayload s i.ip (IA64Add.realSlot i.ri) paired)
  else .nop

private def expectedNopFinish (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (paired : Bool) : List AluSlotOp :=
  let slot := IA64Add.realSlot i.ri
  let next := IA64Slot.SDM.successor i.ip slot paired
  [.control (successShape o.knownIC o.recordIIPA o.trackSuppression i.ip),
   .control (pairedTrap s o i paired),
   .control (pairedAdvance (some (BitVec.ofNat 64 i.ri.val)) i.ip slot paired)] ++
  (if o.trackSuppression then
    [.saveGroup o.nextGroup, .saveFaultSlot (next.slot.setWidth 32), .lookupOrExit o.irqDeferred]
   else [])
private theorem nopFinish_matches (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (paired : Bool) : cNopFinish s o i paired = expectedNopFinish s o i paired := by
  simp only [cNopFinish, expectedNopFinish, pairedTrap, pairedAdvance, IA64Slot.emitNative,
    IA64Slot.emitAdvance, successShape_matches, riShape_matches, IA64Slot.SDM.trapPayload]
  generalize IA64Add.realSlot i.ri = slot
  cases slot <;> cases paired <;> simp [IA64Slot.Slot.number, IA64Slot.SDM.successor,
    IA64Slot.SDM.completionSlot, cSuccessSlot] <;> rfl

def cNopBundle (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) (index : BitVec 2) :
    Option (List AluSlotOp) :=
  let wire := bundleNOP low high ip index
  let i := emittedRecord wire
  let paired := sourcePaired low high ip index
  let physical := if paired then 2 else index
  let nextGroup := cStop ((cTemplate low).setWidth 5) physical
  if wire.getLsbD 394 then
    some (cFeaturePrelude o i ++ cHintIssue o i ++ cNopFinish s {o with nextGroup} i paired)
  else none

def expectedNopBundle (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) (index : BitVec 2) :
    Option (List AluSlotOp) :=
  let wire := nopBundleSpec reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit low high ip index
  let i := emittedRecord wire
  let paired := expectedPaired low index
  let physical := if paired then 2 else index
  let nextGroup := IA64Add.templateAddStop (templateBits low) physical
  if wire.getLsbD 394 then
    some (featurePrelude o i ++ expectedHintIssue o i ++ expectedNopFinish s {o with nextGroup} i paired)
  else none

private theorem expectedNopFinish_supported (t : TailBuilder) (s : IA64Slot.State) (ctx o : AluSlotOptions)
    (i : IA64Tcg.Slot) (paired : Bool) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    (publishSlot t ctx exit site (expectedNopFinish s o i paired)).isSome = true := by
  apply publishes
  intro step member
  simp only [expectedNopFinish, List.mem_append, List.mem_cons, List.not_mem_nil, or_false] at member
  rcases member with (rfl | rfl | rfl) | tail
  · simpa [lowerSlotOp, lowerControl] using
        lowerSuccess t (site + 3) o.knownIC o.recordIIPA o.trackSuppression i.ip
  · unfold pairedTrap
    split <;> split <;> rfl
  · simp only [lowerSlotOp, lowerControl, pairedAdvance]
    let next := IA64Slot.SDM.successor i.ip (IA64Add.realSlot i.ri) paired
    have supported := lowerRi t (site + 3) (some (BitVec.ofNat 64 i.ri.val)) next.slot
    split
    · cases h : lowerEffect t (site + 3) (riShape (some (BitVec.ofNat 64 i.ri.val)) next.slot) <;>
        simp_all [lowerEffect, next]
    · simpa [next] using supported
  · cases tracked : o.trackSuppression <;> simp [tracked] at tail
    rcases tail with rfl | rfl | rfl <;> rfl

theorem publish_NOP (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word)
    (index : BitVec 2) (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi)
    (exit : IA64GenericTail.ExitOptions) (site : Nat)
    (admitted : nopBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit low high index) :
    let actual := (cNopBundle s o low high ip index).bind (publishSlot (sourceTail host abi) o exit site)
    let expected := (expectedNopBundle s o low high ip index).bind (publishSlot (expectedTail abi) o exit site)
    actual = expected ∧ actual.isSome = true := by
  have valid : validTemplate (templateBits low) = true := by
    cases h : validTemplate (templateBits low)
    · simp [nopBundleEncoding, nopBundleSpec, h] at admitted
    · rfl
  have templ : (cTemplate low).setWidth 5 = templateBits low := by rw [bundleTemplate_matches]; simp
  have stop (physical : BitVec 2) :
      cStop ((cTemplate low).setWidth 5) physical = IA64Add.templateAddStop (templateBits low) physical := by
    rw [templ, IA64Add.emittedStop_matches _ _ valid]
  have raw : cNopBundle s o low high ip index = expectedNopBundle s o low high ip index := by
    simp only [cNopBundle, expectedNopBundle, NOP_allowed _ _ _ _ admitted,
      nopPaired_matches _ _ _ _ admitted, nopFinish_matches, hintIssue_matches, featurePrelude_match, stop]
  dsimp only
  rw [raw, sourceTail_matches]
  refine ⟨rfl, ?_⟩
  have chosen : (nopBundleSpec reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit low high ip index).getLsbD 394 =
      true := (nopBundlePresence _ _ _ _ _ _ _ _ _ _ _).trans admitted
  simp only [expectedNopBundle, chosen, if_true, Option.bind_some]
  apply publish_append
  · apply publish_append
    · exact featurePrelude_supported _ _ _ _ _
    · exact hintIssue_supported _ _ _ _ _
  · exact expectedNopFinish_supported _ _ _ _ _ _ _ _

end IA64Hint
