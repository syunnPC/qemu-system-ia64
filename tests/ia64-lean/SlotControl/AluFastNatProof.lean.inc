/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

theorem fastNaTKind_match (tag : Opcode) : cFastNaTKind tag = fastNaTKindSpec tag := by
  cases tag <;> rfl

private theorem fastNaTFact_match (kind : NaTInputs) (l r : PackedNaTFact) :
    cNewNaTFact kind l r = fastKnown kind l r := by
  cases kind <;> cases l <;> cases r <;> rfl

private theorem fastNaTBit_match (kind : NaTInputs) (new : PackedNaTFact) (l r : AluGR)
    (order : ReadEvaluation) : cNewNaTBit kind new l r order = newBitSpec kind new l r order := by
  cases new <;> cases kind <;> cases order <;>
    by_cases zeroLeft : l = 0 <;> by_cases zeroRight : r = 0 <;>
    simp [cNewNaTBit, newBitSpec, packedRead, packedReadSpec, zeroLeft, zeroRight]

theorem fastPackedNat_match (kind : NaTInputs) (dst l r : AluGR) (qp : IA64Tcg.Predicate)
    (clear set : Nat → BitVec 64) (order : ReadEvaluation) :
    cFastPackedNat kind dst l r qp clear set order = fastPackedNatSpec kind dst l r qp clear set order := by
  simp only [cFastPackedNat, fastPackedNatSpec, packedNaTFact_match, fastNaTFact_match, fastNaTBit_match]
  split <;> rename_i guard
  · have condition : ¬ (fastKnown kind (packedNaTFactSpec clear set l) (packedNaTFactSpec clear set r) =
          packedNaTFactSpec clear set dst ∧
        fastKnown kind (packedNaTFactSpec clear set l) (packedNaTFactSpec clear set r) ≠ .unknown) := by
      intro skip
      rcases guard with unknown | changed
      · exact skip.2 unknown
      · exact changed skip.1
    simp [condition]
  · have known := fun unknown => guard (Or.inl unknown)
    have equal := Classical.byContradiction (fun changed => guard (Or.inr changed))
    have oldKnown : packedNaTFactSpec clear set dst ≠ .unknown := fun unknown => known (equal.trans unknown)
    simp [equal, oldKnown]

end IA64Alu
