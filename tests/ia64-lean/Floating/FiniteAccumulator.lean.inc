/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.FiniteAccumulator

theorem exactSignificandProduct (a b : BitVec 64) :
    (sourceProduct a b).toNat = a.toNat * b.toNat := by
  have h : a.toNat * b.toNat < 2^64 * 2^64 :=
    Nat.mul_lt_mul_of_lt_of_le a.isLt (Nat.le_of_lt b.isLt) (by decide)
  unfold sourceProduct
  rw [BitVec.toNat_mul]
  simp only [BitVec.zeroExtend, BitVec.toNat_setWidth' (by decide : 64 ≤ 128)]
  exact Nat.mod_eq_of_lt h

-- The exact product supplies 126 fraction bits. An integer part at least
-- two already has its lead at bit 127; otherwise shift it one bit left.
def productPlacement (product : BitVec 128) (preliminaryExponent : BitVec 32) :
    BitVec 256 × BitVec 32 :=
  let large := (1 : BitVec 128) <<< 127 ≤ product
  ((if large then product.zeroExtend 256 <<< 128 else product.zeroExtend 256 <<< 129),
   preliminaryExponent + if large then 1 else 0)

theorem productPlacementCorrect (product : BitVec 128) (preliminaryExponent : BitVec 32) :
    sourceProductPlacement product preliminaryExponent =
      productPlacement product preliminaryExponent := by
  apply Prod.ext <;> simp only [sourceProductPlacement, productPlacement, Prod.fst, Prod.snd] <;>
    bv_decide

theorem normalizedProductPlacement (a b : BitVec 64) (preliminaryExponent : BitVec 32)
    (aNormal : a.getLsbD 63 = true) (bNormal : b.getLsbD 63 = true) :
    (sourceProductPlacement (sourceProduct a b) preliminaryExponent).1.getLsbD 255 = true := by
  have lowerBound (x : BitVec 64) (normal : x.getLsbD 63 = true) : 2^63 ≤ x.toNat := by
    have lower : (9223372036854775808 : BitVec 64) ≤ x := by bv_decide
    exact BitVec.le_def.mp lower
  have productBound : 2^126 ≤ (sourceProduct a b).toNat := by
    rw [exactSignificandProduct]
    change (2^63 * 2^63 : Nat) ≤ a.toNat * b.toNat
    exact Nat.mul_le_mul (lowerBound a aNormal) (lowerBound b bNormal)
  have placed (p : BitVec 128) (bound : (1 : BitVec 128) <<< 126 ≤ p) :
      (productPlacement p preliminaryExponent).1.getLsbD 255 = true := by
    unfold productPlacement
    bv_decide
  rw [productPlacementCorrect]
  exact placed _ (BitVec.le_def.mpr productBound)

theorem addendPlacementCorrect (mantissa : BitVec 64) :
    sourceAddendPlacement mantissa = mantissa.zeroExtend 256 <<< 192 := by
  unfold sourceAddendPlacement
  bv_decide

-- A shift contributes its quotient and the fact that its integer remainder
-- is nonzero. Reconstructing the retained portion gives an independent test
-- for a nonzero remainder and also handles shifts at or beyond the width.
def alignment (value : BitVec 256) (shift : BitVec 32) : BitVec 256 × Bool :=
  let quotient := value >>> shift.zeroExtend 256
  (quotient, (quotient <<< shift.zeroExtend 256) != value)

set_option maxHeartbeats 8000000 in
theorem alignmentCorrect (hi lo : BitVec 128) (shift : BitVec 32) :
    sourceAlign hi lo shift = alignment (hi ++ lo) shift := by
  apply Prod.ext <;> simp only [sourceAlign, alignment, Prod.fst, Prod.snd] <;> bv_decide

set_option maxHeartbeats 8000000 in
theorem wideAddCorrect (aHi aLo bHi bLo : BitVec 128) :
    let exact := (aHi ++ aLo).zeroExtend 257 + (bHi ++ bLo).zeroExtend 257
    sourceWideAdd aHi aLo bHi bLo = (exact.truncate 256, exact.getLsbD 256) := by
  apply Prod.ext <;> simp only [sourceWideAdd, Prod.fst, Prod.snd] <;> bv_decide

set_option maxHeartbeats 8000000 in
theorem wideSubCorrect (aHi aLo bHi bLo : BitVec 128) :
    sourceWideSub aHi aLo bHi bLo = (aHi ++ aLo) - (bHi ++ bLo) := by
  unfold sourceWideSub
  bv_decide

theorem wideDecrementCorrect (hi lo : BitVec 128) :
    sourceWideDecrement hi lo = (hi ++ lo) - 1 := by
  unfold sourceWideDecrement
  bv_decide

theorem extractNormalizedCorrect (hi lo : BitVec 128) (tail : Bool) :
    let value := hi ++ lo
    sourceExtractNormalized hi lo tail =
      (value.extractLsb' 192 64, value.extractLsb' 128 64,
       value.extractLsb' 0 128 != 0 || tail) := by
  apply Prod.ext <;> simp only [sourceExtractNormalized, Prod.fst, Prod.snd]
  · bv_decide
  · apply Prod.ext <;> bv_decide

end IA64.Floating.FiniteAccumulator
