/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

theorem packedNaTFact_match (clear set : Nat → BitVec 64) (r : AluGR) :
    cPackedNaTFact clear set r = packedNaTFactSpec clear set r := by
  by_cases zero : r = 0 <;> simp [zero, cPackedNaTFact, packedNaTFactSpec, position]

private theorem packedDirty (dirty : DirtyFacts) (r : AluGR) :
    cDirty dirty r = dirtySpec dirty r := by
  simp [cDirty, dirtySpec, dirtyOps_match]

private theorem packedConstant (write : Bool) (old : PackedNaTFact) (r : AluGR) (dirty : DirtyFacts) :
    cPackedConstant write old r dirty = packedClearSetSpec write old r dirty := by
  cases write <;> cases old <;> simp [cPackedConstant, packedClearSetSpec, packedDirty, bank, bit, position]

private theorem packedMasked (old : PackedNaTFact) (r : AluGR) (dirty : DirtyFacts)
    (test : PackedNaTArg) (mask : BitVec 64) (fresh : Nat) :
    cPackedMasked old r dirty test mask fresh = packedMaskedSpec old r dirty test mask fresh := by
  cases old <;> simp [cPackedMasked, packedMaskedSpec, packedDirty, bank, bit, position]

private theorem packedRead (r : AluGR) (fresh : Nat) :
    cPackedRead r fresh = packedReadSpec r fresh := rfl

private theorem packedUnary_match (facts : AluGR → PackedNaTFact) (r s : AluGR) (dirty : DirtyFacts) :
    cUnary facts r s dirty = packedUnary facts r s dirty := by
  cases fact : facts s <;> simp [cUnary, packedUnary, fact, packedDirty, packedConstant,
    packedMasked, bank, bit, position]

private theorem packedMerge_match (facts : AluGR → PackedNaTFact) (r s : AluGR) (dirty : DirtyFacts) :
    cOrFromOne facts r s dirty = packedMerge facts r s dirty := by
  cases fact : facts s <;> simp [cOrFromOne, packedMerge, fact, packedDirty,
    packedConstant, bank, bit, position]

private theorem packedBinary_match (facts : AluGR → PackedNaTFact) (r s t : AluGR) (dirty : DirtyFacts) :
    cBinary facts r s t dirty = packedBinary facts r s t dirty := by
  cases left : facts s <;> cases right : facts t <;> simp [cBinary, packedBinary,
    left, right, packedConstant, packedUnary_match, packedMasked, bank, bit, position]
  by_cases zeroLeft : s = 0 <;> by_cases zeroRight : t = 0 <;>
    simp [zeroLeft, zeroRight, packedDistinctBanks, packedRead, packedReadSpec, bank, bit, position]

theorem packedOrdinary_match (transfer : NatTransfer) (dst left right : AluGR)
    (clear set : Nat → BitVec 64) (dirty : DirtyFacts) :
    cOrdinaryPackedNaT transfer dst left right clear set dirty =
      ordinaryPackedNaTSpec transfer dst left right clear set dirty := by
  have facts : cPackedNaTFact clear set = packedNaTFactSpec clear set :=
    funext (packedNaTFact_match clear set)
  by_cases zero : dst = 0
  · subst dst
    cases transfer with
    | unary e s => simp [cOrdinaryPackedNaT, ordinaryPackedNaTSpec, packedUnary]
    | binary e l r => cases e <;> simp [cOrdinaryPackedNaT, ordinaryPackedNaTSpec, packedBinary]
  · cases transfer with
    | unary e s =>
      cases e <;> cases s <;>
        simp [cOrdinaryPackedNaT, ordinaryPackedNaTSpec, zero, facts, cIntegerUnary, packedUnary,
          packedUnary_match, packedDirty]
      all_goals intro same; simp [same]
    | binary e l r =>
      cases e <;> cases l <;> cases r <;> simp [cOrdinaryPackedNaT, ordinaryPackedNaTSpec,
        zero, facts, cIntegerUnary, packedUnary_match, packedMerge_match, packedBinary_match]
      all_goals (try split) <;> simp_all [packedUnary, packedUnary_match, packedDirty]
      all_goals intro same; simp [← same, zero]

end IA64Alu
