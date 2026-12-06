/- SPDX-License-Identifier: GPL-2.0-or-later -/

theorem sdmRowOfRemaining (single : InstructionRow)
    (paired : BitVec 5 → Slot → Slot → Slot → Word → Observation)
    (keep : Observation → Bool) (expected row : InstructionRow)
    (complete : RemainingBundleContract single paired expected)
    (row_matches : ∀ unit raw address slot,
      (let decoded := expected unit raw address slot
       if keep decoded then decoded else 0) = row unit raw address slot)
    (no_pair : ∀ raw address, row lUnit raw address 1 = 0)
    (low high address : Word) (index : BitVec 2) :
    sdmRowView (cBundle single paired) keep low high address index =
      sdmOrdinaryBundle row low high address index := by
  rw [sdmRowView, complete low high address index]
  unfold remainingBundle sdmOrdinaryBundle
  by_cases admissible : validTemplate (templateBits low) = true ∧ index < 3
  · simp only [admissible.1, admissible.2, true_and, if_true]
    by_cases long : (templateBits low = 4 ∨ templateBits low = 5) ∧ index = 1
    · rw [if_neg (not_not_intro long)]
      simp only [ite_self]
      rcases long with ⟨code, position⟩
      rw [position]
      rcases code with code | code <;> rw [code] <;> exact (no_pair _ _).symm
    · rw [if_pos long]
      exact row_matches _ _ _ _
  · have invalid : ¬(validTemplate (templateBits low) = true ∧ index < 3 ∧
        ¬((templateBits low = 4 ∨ templateBits low = 5) ∧ index = 1)) :=
      fun h => admissible ⟨h.1, h.2.1⟩
    rw [if_neg invalid, if_neg admissible]
    split <;> rfl
