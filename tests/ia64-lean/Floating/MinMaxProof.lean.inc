/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.MinMax

private theorem shiftBounds (n : Nat) (nonzero : n ≠ 0) (fits : n < 2^64) :
    let shift := 63 - n.log2
    n.log2 + shift = 63 ∧ 2^63 ≤ n * 2^shift ∧ n * 2^shift < 2^64 := by
  dsimp only
  have hlog : n.log2 < 64 := (Nat.log2_lt nonzero).mpr fits
  have hsum : n.log2 + (63 - n.log2) = 63 := by omega
  have hsum' : n.log2 + 1 + (63 - n.log2) = 64 := by omega
  have hlo : 2^n.log2 ≤ n := (Nat.le_log2 nonzero).mp (Nat.le_refl _)
  have hhi : n < 2^(n.log2 + 1) := (Nat.log2_lt nonzero).mp (by omega)
  refine ⟨hsum, ?_, ?_⟩
  · simpa only [← Nat.pow_add, hsum] using Nat.mul_le_mul_right (2^(63 - n.log2)) hlo
  · simpa only [← Nat.pow_add, hsum'] using
      Nat.mul_lt_mul_of_pos_right hhi (Nat.pow_pos (by decide) : 0 < 2^(63 - n.log2))


private theorem normalized (m : Word) (exp : Nat) (nonzero : m ≠ 0) :
    let key := exp + 63 - cShift m
    let norm := (m <<< cShift m).toNat
    2^63 ≤ norm ∧ norm < 2^64 ∧ norm * 2^key = (m.toNat * 2^exp) * 2^63 := by
  have hn : m.toNat ≠ 0 := by
    intro h
    apply nonzero
    exact BitVec.eq_of_toNat_eq h
  have ⟨carry, lo, hi⟩ := shiftBounds m.toNat hn m.isLt
  dsimp only [cShift]
  have hexp : exp + 63 - (63 - m.toNat.log2) + (63 - m.toNat.log2) = exp + 63 := by omega
  rw [BitVec.toNat_shiftLeft, Nat.shiftLeft_eq, Nat.mod_eq_of_lt hi]
  refine ⟨lo, hi, ?_⟩
  simp only [Nat.mul_assoc, ← Nat.pow_add]
  rw [Nat.add_comm (63 - m.toNat.log2), hexp]

private theorem normalizedLT (a b x y : Nat)
    (alo : 2^63 ≤ a) (ahi : a < 2^64) (blo : 2^63 ≤ b) (bhi : b < 2^64) :
    (x < y ∨ (x = y ∧ a < b)) ↔ a * 2^x < b * 2^y := by
  have below (u v i j : Nat) (uhi : u < 2^64) (vlo : 2^63 ≤ v) (lt : i < j) :
      u * 2^i < v * 2^j := by
    have h1 : u * 2^i < 2^64 * 2^i := Nat.mul_lt_mul_of_pos_right uhi (Nat.pow_pos (a := 2) (by decide : 0 < 2))
    have h2 : 2^(64+i) ≤ 2^(63+j) := Nat.pow_le_pow_right (by decide) (by omega)
    have h3 := Nat.mul_le_mul_right (2^j) vlo
    rw [← Nat.pow_add] at h1 h3
    exact Nat.lt_of_lt_of_le h1 (Nat.le_trans h2 h3)
  rcases Nat.lt_trichotomy x y with lt | eq | gt
  · simp [lt, below a b x y ahi blo lt]
  · subst y
    simp [Nat.mul_lt_mul_right (Nat.pow_pos (a := 2) (by decide) : 0 < 2^x)]
  · have ng := Nat.not_lt_of_gt (below b a y x bhi alo gt)
    simp [Nat.not_lt_of_gt gt, Nat.ne_of_gt gt, ng]

private theorem cInfinity_matches (fp : Register) : cInfinity fp = infinity fp := by
  dsimp only [cInfinity, cSpecial, infinity, classify, natVal, sign, exponent, significand]
  bv_decide

private theorem cNan_matches (fp : Register) : cNan fp = unordered fp := by
  dsimp only [cNan, cSpecial, unordered, classify, natVal, sign, exponent, significand]
  bv_decide

private theorem cUnnormal_matches (a : Register) (ha : a ≠ natVal) :
    cUnnormal a = unnormal a := by
  dsimp only [cUnnormal, unnormal, cSpecial, cIntegerBit, classify, natVal, exponent, significand] at *
  bv_decide

private theorem cInvalid_matches (a b : Register) :
    (cUnsupported a || cUnsupported b || cSnan a || cSnan b || cNan a || cNan b) =
      (cNan a || cNan b) := by
  dsimp only [cUnsupported, cSnan, cSupportedNan, cIntegerBit, cNan, cSpecial,
    exponent, significand]
  bv_decide

private theorem cCompareFault_matches (a b : Register)
    (ha : a ≠ natVal) (hb : b ≠ natVal) : cCompareFault a b = exception a b := by
  unfold cCompareFault exception
  rw [cInvalid_matches, cNan_matches, cNan_matches, cUnnormal_matches a ha, cUnnormal_matches b hb]

private theorem cExp_matches (fp : Register) :
    cExp fp = effectiveExponent (exponent fp).toNat := by
  unfold cExp effectiveExponent
  simp [BitVec.toNat_eq]

private theorem finiteMagnitude_zero (a : Register) :
    finiteMagnitude a = 0 ↔ significand a = 0 := by
  unfold finiteMagnitude
  simp [Nat.mul_eq_zero, Nat.ne_of_gt (Nat.pow_pos (by decide) : 0 < 2^effectiveExponent (exponent a).toNat), BitVec.toNat_eq]

private theorem cFiniteMagnitude_matches (a b : Register)
    (ha : significand a ≠ 0) (hb : significand b ≠ 0) :
    (cKey a < cKey b ∨ (cKey a = cKey b ∧ cNormalized a < cNormalized b)) ↔
      finiteMagnitude a < finiteMagnitude b := by
  have ⟨loa, hia, eqa⟩ := normalized (significand a) (cExp a) ha
  have ⟨lob, hib, eqb⟩ := normalized (significand b) (cExp b) hb
  change 2^63 ≤ (cNormalized a).toNat at loa
  change (cNormalized a).toNat < 2^64 at hia
  change 2^63 ≤ (cNormalized b).toNat at lob
  change (cNormalized b).toNat < 2^64 at hib
  change (cNormalized a).toNat * 2^(cKey a) = ((significand a).toNat * 2^(cExp a)) * 2^63 at eqa
  change (cNormalized b).toNat * 2^(cKey b) = ((significand b).toNat * 2^(cExp b)) * 2^63 at eqb
  change (_ ∨ (_ ∧ (cNormalized a).toNat < (cNormalized b).toNat)) ↔ _
  rw [normalizedLT _ _ _ _ loa hia lob hib, eqa, eqb, cExp_matches, cExp_matches,
    Nat.mul_lt_mul_right (by decide : 0 < 2^63)]
  rfl

private theorem cMagLT_matches (a b : Register) : cMagLT a b ↔ magLT a b := by
  unfold cMagLT magLT
  rw [cInfinity_matches, cInfinity_matches]
  by_cases ai : infinity a = true
  · simp [ai]
  by_cases bi : infinity b = true
  · simp [ai, bi]
  simp only [Bool.not_eq_true] at ai bi
  simp only [ai, bi, Bool.false_eq_true, if_false, not_false_eq_true, false_or, true_and]
  by_cases az : significand a = 0
  · have ame : finiteMagnitude a = 0 := (finiteMagnitude_zero a).mpr az
    simp [az, ame, Nat.pos_iff_ne_zero, finiteMagnitude_zero]
  by_cases bz : significand b = 0
  · have bme : finiteMagnitude b = 0 := (finiteMagnitude_zero b).mpr bz
    simp [az, bz, bme]
  simp only [az, bz, if_false]
  rw [← cFiniteMagnitude_matches a b az bz]
  by_cases k : cKey a = cKey b <;> simp [k]

private theorem cMagnitude_lt (a b : Register) : cMagnitude a b = .lt ↔ magLT a b := by
  unfold cMagnitude
  by_cases lt : cMagLT a b <;> by_cases gt : cMagLT b a <;>
    simp [lt, gt, ← cMagLT_matches]

private theorem magLT_asymm (a b : Register) (lt : magLT a b) : ¬ magLT b a := by
  unfold magLT at *
  intro gt
  rcases lt.2 with inf | ltab
  · exact gt.1 inf
  rcases gt.2 with inf | gt
  · exact lt.1 inf
  · omega

private theorem cMagnitude_gt (a b : Register) : cMagnitude a b = .gt ↔ magLT b a := by
  unfold cMagnitude
  by_cases lt : cMagLT a b
  · simp [lt, magLT_asymm a b ((cMagLT_matches a b).mp lt)]
  · simp [lt, cMagLT_matches]

private theorem cOppositeZero (fp : Register) (h : cNan fp = false) :
    cZero fp = true ↔ significand fp = 0 := by
  dsimp only [cNan, cSpecial, cZero, exponent, significand] at *
  bv_decide

private theorem infinity_nonzero (fp : Register) (h : infinity fp = true) :
    significand fp ≠ 0 := by
  rw [← cInfinity_matches] at h
  dsimp only [cInfinity, cSpecial] at h
  bv_decide

private theorem cBothZero (a b : Register) (ha : cNan a = false) (hb : cNan b = false)
    (both : (cZero a && cZero b) = true) : ¬ magLT a b ∧ ¬ magLT b a := by
  have az := (cOppositeZero a ha).mp (Bool.and_eq_true_iff.mp both).1
  have bz := (cOppositeZero b hb).mp (Bool.and_eq_true_iff.mp both).2
  have ai : ¬ infinity a := fun h => infinity_nonzero a h az
  have bi : ¬ infinity b := fun h => infinity_nonzero b h bz
  simp [magLT, ai, bi, (finiteMagnitude_zero a).mpr az, (finiteMagnitude_zero b).mpr bz]

private theorem sign_cases (fp : Register) : sign fp = 0 ∨ sign fp = 1 := by
  bv_decide

private theorem cCompare_direction (abs : Bool) (a b : Register) :
    (cCompare abs a b = some .lt ↔ lessThan abs a b) ∧
    (cCompare abs a b = some .gt ↔ lessThan abs b a) := by
  unfold cCompare lessThan
  rw [← cNan_matches, ← cNan_matches]
  cases ha : cNan a <;> cases hb : cNan b <;> simp only [ha, hb, Bool.false_or, Bool.true_or,
    Bool.or_false, Bool.or_true, Bool.false_eq_true, Bool.not_false, Bool.not_true,
    true_and, and_true, false_and, and_false, if_false, if_true, reduceCtorEq, not_true_eq_false, not_false_eq_true, iff_self]
  cases abs
  · by_cases both : (cZero a && cZero b) = true
    · have ⟨lab, lba⟩ := cBothZero a b ha hb both
      have az := (cOppositeZero a ha).mp (Bool.and_eq_true_iff.mp both).1
      have bz := (cOppositeZero b hb).mp (Bool.and_eq_true_iff.mp both).2
      have ai : ¬ infinity a := fun h => infinity_nonzero a h az
      have bi : ¬ infinity b := fun h => infinity_nonzero b h bz
      simp only [both, Bool.false_or, Bool.false_eq_true, if_false, if_true, Option.some.injEq,
        cMagnitude_lt, cMagnitude_gt, lab, lba, false_iff, true_and]
      constructor <;> unfold signedLT <;>
        split <;> simp [lab, lba, az, bz, ai, bi]
    · have distinct : significand a ≠ 0 ∨ significand b ≠ 0 := by
        by_cases az : significand a = 0
        · right
          intro bz
          exact both (Bool.and_eq_true_iff.mpr ⟨(cOppositeZero a ha).mpr az, (cOppositeZero b hb).mpr bz⟩)
        · exact Or.inl az
      have nbo : ¬ (cZero a = true ∧ cZero b = true) := by simpa using both
      have nab : infinity a ∨ significand a ≠ 0 ∨ significand b ≠ 0 ∨ infinity b := by
        exact distinct.elim (fun h => Or.inr (Or.inl h)) (fun h => Or.inr (Or.inr (Or.inl h)))
      have nba : infinity b ∨ significand b ≠ 0 ∨ significand a ≠ 0 ∨ infinity a := by
        exact distinct.elim (fun h => Or.inr (Or.inr (Or.inl h))) (fun h => Or.inr (Or.inl h))
      rcases sign_cases a with sa | sa <;> rcases sign_cases b with sb | sb <;>
        cases cm : cMagnitude a b <;>
        have cl := cMagnitude_lt a b <;> have cg := cMagnitude_gt a b <;>
        simp_all [negative, signedLT, Ordering.swap, if_neg nbo]
  · simp [cMagnitude_lt, cMagnitude_gt]

private theorem cTakeLeft_matches (form : Form) (max abs : Bool) (a b : Register)
    (mode : (max, abs) = (match form with
      | .fmin => (false, false) | .fmax => (true, false)
      | .famin => (false, true) | .famax => (true, true))) :
    (if cTakeLeft max abs a b then a else b) = select form a b := by
  have h := cCompare_direction abs a b
  cases form <;> cases max <;> cases abs <;>
    simp_all [cTakeLeft, select]

private theorem cRaw_matches (src : Source) : cRaw src = sourceValue src := by
  unfold cRaw
  rw [cReadSpill_matches]
  generalize sourceValue src = fp
  unfold spill
  bv_decide

private theorem cCopy_matches (src : Source) : cCopy src = sourceValue src := by
  cases src with
  | nat => exact (cSpillResult_matches _).trans ((fillSpill _).trans cNaT_matches)
  | zero => exact (loadDouble _).trans cFixedZero_matches
  | one => exact (loadDouble _).trans cFixedOne_matches
  | binary raw => exact loadDouble raw
  | integer sig => exact cInteger_matches sig
  | extended fp => rw [cCopy, cSpillResult_matches, spillBits, fillSpill]; rfl

private theorem cWrite_matches (s : State) (dest : BitVec 7) (writable : 1 < dest) (val : Register) :
    cWrite s dest val = write s dest val := by
  have good : ¬ dest ≤ 1 := by bv_decide
  simp only [cWrite, write, cProjectedWrite, if_neg good, if_false, helperMark_matches]
  rfl

private theorem cRestore_matches (s : State) (dest : BitVec 7) (val : Register) :
    cRestore s (write s dest val) dest = s := by
  have fr : (fun index => if index = dest then s.fr index
      else if index = dest then val else s.fr index) = s.fr := by
    funext index
    by_cases h : index = dest <;> simp [h]
  have psr : (markFpModified dest s.psr &&& ~~~((1 <<< 4) ||| (1 <<< 5) : Word)) |||
      (s.psr &&& ((1 <<< 4) ||| (1 <<< 5) : Word)) = s.psr := by
    dsimp only [markFpModified, fpModifiedBit]
    bv_decide
  simp only [cRestore, write, fr, psr]

private theorem sf_cases (sf : BitVec 2) : sf = 0 ∨ sf = 1 ∨ sf = 2 ∨ sf = 3 := by
  bv_decide

private theorem cMasked_matches (fpsr : Word) (sf : BitVec 2) (f : Fault)
    (valid : fpsr.getLsbD 12 = false) :
    cMasked fpsr sf f ↔ masked fpsr sf f = true := by
  have td (x : Word) : (x &&& 0x7f) &&& 64 ≠ 0 ↔ x.getLsbD 6 = true := by
    bv_decide
  have flags (f : Fault) :
      cFaultBits f &&& ~~~(fpsr &&& 0x3f) = 0 ↔
        fpsr.getLsbD (if f = .invalid then 0 else 1) = true := by
    cases f <;> dsimp only [cFaultBits, reduceCtorEq, if_true, if_false] <;> bv_decide
  have pos : 6 + sf.toNat * 13 + 6 = 12 + 13 * sf.toNat := by omega
  unfold cMasked cMask masked
  simp only [td, BitVec.getLsbD_ushiftRight, pos]
  by_cases h : sf = 0
  · subst sf
    change (cFaultBits f &&& ~~~(if fpsr.getLsbD 12 = true then 0x3f else fpsr &&& 0x3f) = 0) ↔ _
    rw [valid]
    exact flags f
  · by_cases td : fpsr.getLsbD (12 + 13 * sf.toNat) = true
    · have yes : cFaultBits f &&& ~~~(0x3f : Word) = 0 := by cases f <;> decide
      rw [if_pos td, yes]
      simp only [td, bne_iff_ne, Bool.and_true, Bool.or_eq_true, true_iff]
      exact Or.inl h
    · rw [if_neg td]
      rw [flags]
      have disabled : fpsr.getLsbD (12 + 13 * sf.toNat) = false := by
        cases hbit : fpsr.getLsbD (12 + 13 * sf.toNat)
        · rfl
        · exact False.elim (td hbit)
      simp only [disabled, Bool.and_false, Bool.false_or]

private theorem cEndRestore_matches (s : State) (dest : BitVec 7) (val : Register)
    (sf : BitVec 2) (f : Fault) (valid : s.fpsr.getLsbD 12 = false)
    (enabled : ¬ masked s.fpsr sf f = true) :
    cEndRestore s (write s dest val) dest sf = s := by
  have active (m : Word) (f : Fault) (h : cFaultBits f &&& ~~~m ≠ 0) :
      (~~~m &&& 0x3f) &&& 0x7 ≠ 0 := by
    cases f <;> dsimp only [cFaultBits] at h <;> bv_decide
  have unmasked : ¬ cMasked s.fpsr sf f := fun h => enabled ((cMasked_matches _ _ _ valid).mp h)
  rw [cEndRestore, if_pos (active _ _ unmasked), cRestore_matches]

private theorem cFlags_matches (sf : BitVec 2) (fault : Fault) :
    cFaultBits fault <<< (6 + sf.toNat * 13 + 7) = (1 : Word) <<< flagIndex sf fault := by
  rcases sf_cases sf with h | h | h | h <;> subst sf <;> cases fault <;> decide

private theorem cDInput_matches (a b : Register) :
    cDInput a b = true ↔ cCompareFault a b = some .denormal := by
  unfold cDInput cCompareFault
  rw [cInvalid_matches]
  have nan : (cUnsupported a || cUnsupported b || cSupportedNan a || cSupportedNan b) =
      (cNan a || cNan b) := by
    dsimp only [cUnsupported, cSupportedNan, cIntegerBit, cNan, cSpecial, exponent, significand]
    bv_decide
  rw [nan]
  cases cNan a <;> cases cNan b <;> cases cUnnormal a <;> cases cUnnormal b <;> decide

-- Post-admission helper: the source views are captured before the destination
-- write. In particular, the destination can alias either source.
private theorem helper_matches (form : Form) (s : State) (dest : BitVec 7) (a b : Source)
    (context : BitVec 32) (writable : 1 < dest) (ha : canonicalSource a)
    (hb : canonicalSource b) (valid : s.fpsr.getLsbD 12 = false) :
    implementation form s dest a b context =
      execute form s dest (sourceValue a) (sourceValue b) (context.extractLsb' 0 2) := by
  unfold implementation execute
  simp only [cIsNaT_matches a ha, cIsNaT_matches b hb, cRaw_matches, cWrite_matches _ _ writable,
    cCopy_matches]
  by_cases nat : sourceValue a = natVal ∨ sourceValue b = natVal
  · simp only [if_pos nat]; rfl
  simp only [if_neg nat]
  obtain ⟨na, nb⟩ := not_or.mp nat
  have cf := cCompareFault_matches (sourceValue a) (sourceValue b) na nb
  have modes (f : Form) : cMode f = (match f with
      | .fmin => (false, false) | .fmax => (true, false)
      | .famin => (false, true) | .famax => (true, true)) := by cases f <;> rfl
  have choose := cTakeLeft_matches form (cMode form).1 (cMode form).2 (sourceValue a)
    (sourceValue b) (by simpa using modes form)
  have picked (lhs : Bool) : sourceValue (if lhs then a else b) =
      (if lhs then sourceValue a else sourceValue b) := by cases lhs <;> rfl
  rw [picked, choose]
  unfold cEarlyD
  simp only [Bool.and_eq_true_iff, cDInput_matches, cf, cMasked_matches _ _ _ valid,
    decide_eq_true_eq]
  cases resp : exception (sourceValue a) (sourceValue b) with
  | none => simp [resp]
  | some fault =>
    have flags := cFlags_matches (context.extractLsb' 0 2) fault
    cases fault
    · simp only [Option.some.injEq, reduceCtorEq, false_and, if_false, flags]
      split
      · rfl
      · rename_i enabled
        rw [cEndRestore_matches _ _ _ _ .invalid valid enabled]
    · simp only [true_and, flags, write]
      cases hm : masked s.fpsr (context.extractLsb' 0 2) .denormal <;> simp [hm]

theorem helper_refines (form : Form) (s : State) (dest : BitVec 7) (a b : Source)
    (context : BitVec 32) (writable : 1 < dest) (ha : canonicalSource a)
    (hb : canonicalSource b) (valid : s.fpsr.getLsbD 12 = false)
    (defined : selectionDefined s (sourceValue a) (sourceValue b) (context.extractLsb' 0 2)) :
    sdmStep form s dest (sourceValue a) (sourceValue b) (context.extractLsb' 0 2) =
      some (implementation form s dest a b context) := by
  simp only [sdmStep, if_pos defined, helper_matches _ _ _ _ _ _ writable ha hb valid]

end IA64.Floating.MinMax
