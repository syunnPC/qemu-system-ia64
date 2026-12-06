/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Hint.BranchPrediction

open IA64Alu FullDecodeSpec FullDecodeImplementation

-- SDM Vol. 3 pages 3:32–33 and Tables 4-54/4-55. The B6
-- IP-relative and B7 indirect/return forms are all unqualified.
def form (raw : Slot) : Prop :=
  raw.extractLsb' 37 4 = 7 ∨
    (raw.extractLsb' 37 4 = 2 ∧
      (raw.extractLsb' 27 6 = 16 ∨ raw.extractLsb' 27 6 = 17))

def assigned (low high : Word) (index : BitVec 2) : Prop :=
  let t := templateBits low
  validTemplate t = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit t index = bUnit ∧
    form (slotBits low high index)

theorem admission (low high : Word) (index : BitVec 2) :
    assigned low high index ↔
      aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.branch .predict) low high index := by
  rfl

private theorem recordUnqualified (unit : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 8) :
    (emittedRecord (aRecord (.branch .predict) unit raw ip index)).qp = 0 := by
  have extract (r1 r2 r3 : BitVec 8) (tail : BitVec 194) :
      let wire := 1#1 ++ unit.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index ++
        0#8 ++ r1 ++ r2 ++ r3 ++ tail
      wire.extractLsb' 218 6 = 0 := by
    dsimp only
    bv_decide
  have field := extract (aR1 (.branch .predict) raw) (aR2 (.branch .predict) raw)
    (aR3 (.branch .predict) raw) (aRecordTail (.branch .predict) raw)
  apply Fin.ext
  exact congrArg BitVec.toNat field

private theorem rawUnqualified (low high ip : Word) (index : BitVec 2)
    (legal : assigned low high index) :
    (emittedRecord (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch .predict) low high ip index)).qp = 0 := by
  obtain ⟨t, i, unit, row⟩ :=
    (admission low high index).mp legal
  unfold aBundle
  simp only [t, i, true_and, if_true, decide_true]
  unfold aOpcode
  rw [if_pos ⟨unit, row⟩]
  exact recordUnqualified _ _ _ _

/-- Architectural BRP has an empty instruction body for all three forms.
The only emitted generic operations are the shared slot prelude and
completion publication, both with the same decoded slot coordinates. -/
theorem noInstructionEffects (s : IA64Slot.State) (o : AluSlotOptions)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi)
    (exit : IA64GenericTail.ExitOptions) (site : Nat)
    (low high ip : Word) (index : BitVec 2) (legal : assigned low high index) :
    let actual := (cHintBundle s o .BRP low high ip index).bind
      (publishSlot (sourceTail host abi) o exit site)
    let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.branch .predict) low high ip index
    let shared := featurePrelude o (emittedRecord wire) ++ featureCompletion s o (emittedRecord wire)
    actual = publishSlot (expectedTail abi) o exit site shared ∧ actual.isSome = true := by
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.branch .predict) low high ip index
  have admission := (admission low high index).mp legal
  obtain ⟨eq, accepted⟩ := BRP_complete low high ip index
  have present := accepted.mpr admission
  have presentReference : wire.getLsbD 394 = true := by
    change (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.branch .predict)
       low high ip index).getLsbD 394 = true
    rw [← eq]
    exact present
  have q := rawUnqualified low high ip index legal
  have issue : expectedHintIssue o (emittedRecord wire) = [] := by
    unfold expectedHintIssue
    split
    · cases known : o.facts.predicate with
      | none => simp [wire, q, predicateGateSpec]
      | some b => cases b <;> rfl
    · rfl
  dsimp only [wire] at presentReference issue
  dsimp only
  simp only [cHintBundle, decoder, eq, presentReference, if_true, Option.bind_some, hintSlot_matches,
    expectedHintSlot, issue, List.append_nil, sourceTail_matches]
  apply And.intro rfl
  apply publish_append
  · exact featurePrelude_supported _ _ _ _ _
  · exact featureCompletion_supported _ _ _ _ _ _

-- MIB supplies a B slot at physical slot 2. Each example uses a
-- distinct assigned prediction form in that slot.
theorem formsReachable :
    assigned 0x10 0x7000000000000000 2 ∧
    assigned 0x10 0x2040000000000000 2 ∧
    assigned 0x10 0x2044000000000000 2 := by
  unfold assigned form
  decide

theorem family :
    (assigned 0x10 0x7000000000000000 2 ∧
      assigned 0x10 0x2040000000000000 2 ∧
      assigned 0x10 0x2044000000000000 2) ∧
    ∀ (s : IA64Slot.State) (o : AluSlotOptions)
      (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi)
      (exit : IA64GenericTail.ExitOptions) (site : Nat)
      (low high ip : Word) (index : BitVec 2), assigned low high index →
      let actual := (cHintBundle s o .BRP low high ip index).bind
        (publishSlot (sourceTail host abi) o exit site)
      let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
        (.branch .predict) low high ip index
      let shared := featurePrelude o (emittedRecord wire) ++ featureCompletion s o (emittedRecord wire)
      actual = publishSlot (expectedTail abi) o exit site shared ∧ actual.isSome = true :=
  ⟨formsReachable, noInstructionEffects⟩

end IA64Hint.BranchPrediction
