/- SPDX-License-Identifier: GPL-2.0-or-later -/

theorem palWidth_matches (bytes : Word) : cPalWidth bytes = validIoWidth bytes := by
  unfold cPalWidth validIoWidth
  bv_decide

theorem palArgs_matches (a b c : Word) : cPalArgsZero a b c = staticArgumentsZero a b c := by
  unfold cPalArgsZero staticArgumentsZero
  apply decide_eq_decide.mpr
  exact Iff.intro (by rintro ⟨rfl, rfl, rfl⟩; rfl) (by intro h; bv_decide)

theorem palUnsupported_matches (regs : Nat → Word) (reg : Nat) :
    cPalUnsupported regs reg = unsupportedResults regs reg := by
  unfold cPalUnsupported unsupportedResults
  by_cases is8 : reg = 8
  · subst reg
    rfl
  · by_cases is9 : reg = 9
    · subst reg
      rfl
    · by_cases is10 : reg = 10
      · subst reg
        rfl
      · by_cases is11 : reg = 11
        · subst reg
          rfl
        · have outside : ¬ (9 ≤ reg ∧ reg ≤ 11) := by omega
          simp only [is8, is9, is10, is11, outside, if_false]

theorem grNat_matches (lo hi : Word) (reg : BitVec 32) (defined : reg < 128) :
    cGrNaT lo hi reg = grNaT (hi ++ lo) reg := by
  unfold cGrNaT grNaT
  bv_decide

theorem putGrNat_matches (lo hi : Word) (reg : BitVec 32) (value : Bool) (defined : reg < 128) :
    cPutGrNaT lo hi reg value = putGrNaT (hi ++ lo) reg value := by
  unfold cPutGrNaT putGrNaT
  cases value <;> bv_decide

theorem palTags_matches (tags : BitVec 128) : cPalClearsTags tags = defaultStatusTags tags := by
  unfold cPalClearsTags defaultStatusTags
  change cPutGrNaT _ _ 11 false = _
  simp only [cPutGrNaT, List.range'_succ, List.range'_zero, List.foldl_cons, List.foldl_nil]
  bv_decide

theorem staticDefaultRoute (index : Word) (optional : index ∈ staticDefaultIndices) :
    cPalRoutesDefault index = true ∧ cPalPopsFrame index = false := by
  simp only [staticDefaultIndices, List.mem_cons, List.not_mem_nil, or_false] at optional
  rcases optional with h | h | h | h | h | h <;> subst index <;> decide

theorem stackedDefaultRoute (index : Word) (optional : index ∈ stackedDefaultIndices) :
    cPalRoutesDefault index = true ∧ cPalPopsFrame index = true := by
  simp only [stackedDefaultIndices, List.mem_cons, List.not_mem_nil, or_false] at optional
  rcases optional with h | h | h | h | h | h | h | h | h | h | h | h | h | h <;> subst index <;> decide

theorem returnStatus_matches (file : RegisterFile) (status : Word) :
    cReturnStatus file status = palStatusWords file status := by
  funext r
  unfold cReturnStatus palStatusWords
  by_cases is8 : r = 8
  · subst r
    rfl
  · by_cases is9 : r = 9
    · subst r
      rfl
    · by_cases is10 : r = 10
      · subst r
        rfl
      · by_cases is11 : r = 11
        · subst r
          rfl
        · have outside : ¬ (9 ≤ r ∧ r ≤ 11) := by omega
          simp only [is8, is9, is10, is11, outside, if_false]

theorem drainStatus_matches (a b c : Word) : cPalDrainStatus a b c = drainStatus a b c := by
  unfold cPalDrainStatus cPalArgsZero drainStatus
  simp

theorem cacheInitStatus_matches (level kind restriction : Word) :
    cPalCacheStatus level kind restriction = cacheInitStatus level kind restriction := by
  unfold cPalCacheStatus cacheInitStatus
  bv_decide

theorem palMcDrain_matches (file : RegisterFile) :
    cPalMcDrain file = palStatusWords file (drainStatus (file 29) (file 30) (file 31)) := by
  rw [cPalMcDrain, returnStatus_matches, drainStatus_matches]

theorem palCacheInit_matches (file : RegisterFile) :
    cPalCacheInit file = palStatusWords file (cacheInitStatus (file 29) (file 30) (file 31)) := by
  rw [cPalCacheInit, returnStatus_matches, cacheInitStatus_matches]
