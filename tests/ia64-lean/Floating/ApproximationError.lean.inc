/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Approximation

def capDen : Nat := 2 ^ 22

def recipCap : Nat := 8865

def sqrtCap : Nat := 9208

def recipCoefficient (index : BitVec 8) : Nat :=
  1024 + (sdmRecipTable index).toNat

def sqrtCoefficient (index : BitVec 8) : Nat :=
  let mantissa := 1024 + (sdmSqrtTable index).toNat
  (if index.toNat < 128 then 2 else 1) * mantissa * mantissa

theorem recipEndpointBounds : ∀ index : BitVec 8,
    (capDen - recipCap) * 2 ^ 19 <
      capDen * recipCoefficient index * (256 + index.toNat) ∧
    capDen * recipCoefficient index * (257 + index.toNat) <
      (capDen + recipCap) * 2 ^ 19 := by
  native_decide

theorem sqrtEndpointBounds : ∀ index : BitVec 8,
    (capDen - sqrtCap) ^ 2 * 2 ^ 29 <
      capDen ^ 2 * sqrtCoefficient index * (128 + index.toNat % 128) ∧
    capDen ^ 2 * sqrtCoefficient index * (129 + index.toNat % 128) <
      (capDen + sqrtCap) ^ 2 * 2 ^ 29 := by
  native_decide

-- The advertised limits are < 2^(-8886/1000) and < 2^(-8831/1000).
-- Raising positive ratios to the power 1000 avoids floating-point arithmetic.
theorem recipCapBelowPrintedLimit :
    recipCap ^ 1000 * 2 ^ 8886 < capDen ^ 1000 := by
  native_decide

theorem sqrtCapBelowPrintedLimit :
    sqrtCap ^ 1000 * 2 ^ 8831 < capDen ^ 1000 := by
  native_decide

theorem recipBinBound (index : BitVec 8) (mantissa : Nat)
    (lower : (256 + index.toNat) * 2 ^ 55 ≤ mantissa)
    (upper : mantissa ≤ (257 + index.toNat) * 2 ^ 55) :
    (capDen - recipCap) * 2 ^ 74 <
      capDen * recipCoefficient index * mantissa ∧
    capDen * recipCoefficient index * mantissa <
      (capDen + recipCap) * 2 ^ 74 := by
  obtain ⟨lo, hi⟩ := recipEndpointBounds index
  constructor
  · have fact := Nat.mul_lt_mul_of_pos_right lo (show 0 < 2 ^ 55 by decide)
    rw [Nat.mul_assoc (capDen - recipCap), ← Nat.pow_add, Nat.mul_assoc] at fact
    exact Nat.lt_of_lt_of_le fact (Nat.mul_le_mul_left _ lower)
  · have fact := Nat.mul_lt_mul_of_pos_right hi (show 0 < 2 ^ 55 by decide)
    rw [Nat.mul_assoc (capDen + recipCap), ← Nat.pow_add, Nat.mul_assoc] at fact
    exact Nat.lt_of_le_of_lt (Nat.mul_le_mul_left _ upper) fact

theorem sqrtBinBound (index : BitVec 8) (mantissa : Nat)
    (lower : (128 + index.toNat % 128) * 2 ^ 56 ≤ mantissa)
    (upper : mantissa ≤ (129 + index.toNat % 128) * 2 ^ 56) :
    (capDen - sqrtCap) ^ 2 * 2 ^ 85 <
      capDen ^ 2 * sqrtCoefficient index * mantissa ∧
    capDen ^ 2 * sqrtCoefficient index * mantissa <
      (capDen + sqrtCap) ^ 2 * 2 ^ 85 := by
  obtain ⟨lo, hi⟩ := sqrtEndpointBounds index
  constructor
  · have fact := Nat.mul_lt_mul_of_pos_right lo (show 0 < 2 ^ 56 by decide)
    rw [Nat.mul_assoc ((capDen - sqrtCap) ^ 2), ← Nat.pow_add, Nat.mul_assoc] at fact
    exact Nat.lt_of_lt_of_le fact (Nat.mul_le_mul_left _ lower)
  · have fact := Nat.mul_lt_mul_of_pos_right hi (show 0 < 2 ^ 56 by decide)
    rw [Nat.mul_assoc ((capDen + sqrtCap) ^ 2), ← Nat.pow_add, Nat.mul_assoc] at fact
    exact Nat.lt_of_le_of_lt (Nat.mul_le_mul_left _ upper) fact

private theorem sqrtIndexLow (exp : BitVec 17) (mantissa : BitVec 64) :
    (sdmSqrtIndex exp mantissa).toNat % 128 = (mantissa.extractLsb' 56 7).toNat := by
  have low : (sdmSqrtIndex exp mantissa).setWidth 7 = mantissa.extractLsb' 56 7 := by
    unfold sdmSqrtIndex
    bv_decide
  exact congrArg BitVec.toNat low

private theorem recipBucket (mantissa : BitVec 64) (normal : mantissa.msb = true) :
    (256 + (sdmRecipIndex mantissa).toNat) * 2 ^ 55 ≤ mantissa.toNat ∧
    mantissa.toNat ≤ (257 + (sdmRecipIndex mantissa).toNat) * 2 ^ 55 := by
  have lower := BitVec.toNat_ge_of_msb_true normal
  have upper := mantissa.isLt
  simp only [sdmRecipIndex, BitVec.extractLsb'_toNat, Nat.shiftRight_eq_div_pow]
  omega

private theorem sqrtBucket (exp : BitVec 17) (mantissa : BitVec 64) (normal : mantissa.msb = true) :
    (128 + (sdmSqrtIndex exp mantissa).toNat % 128) * 2 ^ 56 ≤ mantissa.toNat ∧
    mantissa.toNat ≤ (129 + (sdmSqrtIndex exp mantissa).toNat % 128) * 2 ^ 56 := by
  have lower := BitVec.toNat_ge_of_msb_true normal
  have upper := mantissa.isLt
  simp only [sqrtIndexLow, BitVec.extractLsb'_toNat, Nat.shiftRight_eq_div_pow]
  omega

private theorem recipCoefficientFromSpill : ∀ index : BitVec 8,
    ((cRecipTable index).setWidth 64 <<< 53).toNat / 2 ^ 53 = recipCoefficient index := by
  native_decide

private theorem sqrtCoefficientFromSpill : ∀ index : BitVec 8,
    (if index.toNat < 128 then 2 else 1) *
      (((cSqrtTable index).setWidth 64 <<< 53).toNat / 2 ^ 53) ^ 2 = sqrtCoefficient index := by
  native_decide

theorem recipProducedRelativeBound (dest : BitVec 7) (sign : Bool) (exp : BitVec 17)
    (mantissa : BitVec 64) (normal : mantissa.msb = true) :
    let produced := (cRecip dest sign exp mantissa).lo.toNat / 2 ^ 53
    (capDen - recipCap) * 2 ^ 74 < capDen * produced * mantissa.toNat ∧
    capDen * produced * mantissa.toNat < (capDen + recipCap) * 2 ^ 74 := by
  dsimp only [cRecip, cPack]
  rw [recipIndexMatches, recipCoefficientFromSpill]
  exact recipBinBound _ _ (recipBucket mantissa normal).1 (recipBucket mantissa normal).2

theorem sqrtProducedSquaredRelativeBound (dest : BitVec 7) (exp : BitVec 17) (mantissa : BitVec 64)
    (normal : mantissa.msb = true) :
    let produced := (cSqrt dest exp mantissa).lo.toNat / 2 ^ 53
    let parityScale := if (sdmSqrtIndex exp mantissa).toNat < 128 then 2 else 1
    (capDen - sqrtCap) ^ 2 * 2 ^ 85 <
      capDen ^ 2 * (parityScale * produced ^ 2) * mantissa.toNat ∧
    capDen ^ 2 * (parityScale * produced ^ 2) * mantissa.toNat <
      (capDen + sqrtCap) ^ 2 * 2 ^ 85 := by
  dsimp only [cSqrt, cPack]
  rw [sqrtIndexMatches, sqrtCoefficientFromSpill]
  exact sqrtBinBound _ _ (sqrtBucket exp mantissa normal).1 (sqrtBucket exp mantissa normal).2

theorem reciprocalAssistRange (num den : BitVec 17) (noAssist : ¬ cRecipAssist num den) :
    den ≤ 0x1fffd := by
  unfold cRecipAssist at noAssist
  bv_decide

def biasedOutput (write : Write) : BitVec 17 := write.hi.extractLsb' 0 17

private theorem reciprocalUnsignedIdentity (result exp : BitVec 17)
    (identity : result.setWidth 32 + exp.setWidth 32 = 131069) :
    result.toNat + exp.toNat = 131069 := by
  have derived := congrArg BitVec.toNat identity
  have lhs := result.isLt
  have rhs := exp.isLt
  simp only [BitVec.toNat_add, BitVec.toNat_setWidth' (show 17 ≤ 32 by decide)] at derived
  change (result.toNat + exp.toNat) % 2 ^ 32 = 131069 at derived
  change result.toNat + exp.toNat = 131069
  omega

theorem reciprocalExponentCancellation (dest : BitVec 7) (sign : Bool) (exp : BitVec 17)
    (mantissa : BitVec 64) (inRange : exp ≤ 0x1fffd) :
    (biasedOutput (cRecip dest sign exp mantissa)).toNat + exp.toNat = 2 * 65535 - 1 := by
  apply reciprocalUnsignedIdentity
  dsimp only [biasedOutput, cRecip, cRecipExp, cPack]
  bv_decide

def sqrtParity (exp : BitVec 17) : Nat :=
  if exp.getLsbD 0 then 0 else 1

private theorem sqrtUnsignedIdentity (result exp : BitVec 17)
    (identity : 2 * result.setWidth 32 + exp.setWidth 32 =
      if exp.getLsbD 0 then 196603 else 196604) :
    2 * result.toNat + exp.toNat = 3 * 65535 - 2 + sqrtParity exp := by
  have derived := congrArg BitVec.toNat identity
  have lhs := result.isLt
  have rhs := exp.isLt
  cases parity : exp.getLsbD 0
  · simp only [parity, Bool.false_eq_true, ↓reduceIte, sqrtParity] at derived ⊢
    change ((2 * result.toNat) % 2 ^ 32 + exp.toNat) % 2 ^ 32 = 196604 at derived
    omega
  · simp only [parity, ↓reduceIte, sqrtParity] at derived ⊢
    change ((2 * result.toNat) % 2 ^ 32 + exp.toNat) % 2 ^ 32 = 196603 at derived
    omega

theorem sqrtExponentCancellation (dest : BitVec 7) (exp : BitVec 17) (mantissa : BitVec 64) :
    2 * (biasedOutput (cSqrt dest exp mantissa)).toNat + exp.toNat =
      3 * 65535 - 2 + sqrtParity exp := by
  apply sqrtUnsignedIdentity
  dsimp only [biasedOutput, cSqrt, cSqrtExp, cPack]
  bv_decide

theorem sqrtParityMatchesAddress (exp : BitVec 17) (mantissa : BitVec 64) :
    (if (sdmSqrtIndex exp mantissa).toNat < 128 then 2 else 1) = 2 ^ sqrtParity exp := by
  have lower : ((sdmSqrtIndex exp mantissa).ult 128) = !exp.getLsbD 0 := by
    unfold sdmSqrtIndex
    bv_decide
  have test := BitVec.ult_iff_toNat_lt (x := sdmSqrtIndex exp mantissa) (y := 128)
  have negated : (!exp.getLsbD 0) = true ↔ exp.getLsbD 0 = false := by
    cases exp.getLsbD 0 <;> decide
  rw [lower, negated] at test
  change (exp.getLsbD 0 = false) ↔ (sdmSqrtIndex exp mantissa).toNat < 128 at test
  cases parity : exp.getLsbD 0
  · rw [if_pos (test.mp parity)]
    unfold sqrtParity
    rw [parity]
    decide
  · have upper : ¬ (sdmSqrtIndex exp mantissa).toNat < 128 := by
      intro impossible
      exact Bool.noConfusion (parity.symm.trans (test.mpr impossible))
    rw [if_neg upper]
    unfold sqrtParity
    rw [parity]
    decide

end IA64Approximation
