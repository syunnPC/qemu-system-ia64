/- SPDX-License-Identifier: GPL-2.0-or-later -/

def sdmRecipIndex (mantissa : BitVec 64) : BitVec 8 :=
  mantissa.extractLsb' 55 8

def sdmSqrtIndex (exp : BitVec 17) (mantissa : BitVec 64) : BitVec 8 :=
  exp.extractLsb' 0 1 ++ mantissa.extractLsb' 56 7

def sdmRecip (dest : BitVec 7) (sign : Bool) (exp : BitVec 17) (mantissa : BitVec 64) : Write :=
  let fraction := sdmRecipTable (sdmRecipIndex mantissa)
  ⟨dest, (1 <<< 63) ||| (fraction.setWidth 64 <<< 53),
    (BitVec.ofBool sign).setWidth 64 <<< 17 ||| (0x1fffd - exp.setWidth 64)⟩

def sdmSqrt (dest : BitVec 7) (exp : BitVec 17) (mantissa : BitVec 64) : Write :=
  let fraction := sdmSqrtTable (sdmSqrtIndex exp mantissa)
  let unbiased := exp.setWidth 64 - 0xffff
  ⟨dest, (1 <<< 63) ||| (fraction.setWidth 64 <<< 53), 0xfffe - unbiased.sshiftRight 1⟩

theorem recipTableMatches : ∀ index, cRecipTable index = 0x400 ||| sdmRecipTable index := by
  native_decide

theorem sqrtTableMatches : ∀ index, cSqrtTable index = 0x400 ||| sdmSqrtTable index := by
  native_decide

theorem recipIndexMatches (mantissa : BitVec 64) : cRecipIndex mantissa = sdmRecipIndex mantissa := by
  unfold cRecipIndex sdmRecipIndex
  bv_decide

theorem sqrtIndexMatches (exponent : BitVec 17) (mantissa : BitVec 64) :
    cSqrtIndex exponent mantissa = sdmSqrtIndex exponent mantissa := by
  unfold cSqrtIndex sdmSqrtIndex
  bv_decide

theorem recipWriteMatches (dest : BitVec 7) (sign : Bool) (exp : BitVec 17) (mantissa : BitVec 64)
    (inRange : exp ≤ 0x1fffd) : cRecip dest sign exp mantissa = sdmRecip dest sign exp mantissa := by
  unfold cRecip sdmRecip
  rw [recipIndexMatches, recipTableMatches]
  generalize sdmRecipTable (sdmRecipIndex mantissa) = fraction
  have significand : ((0x400 ||| fraction).setWidth 64 <<< 53) =
      ((1 <<< 63) ||| (fraction.setWidth 64 <<< 53)) := by bv_decide
  rw [significand]
  have exponent : (cPack dest sign (cRecipExp exp) 0).hi =
      (BitVec.ofBool sign).setWidth 64 <<< 17 ||| (0x1fffd - exp.setWidth 64) := by
    simp only [cRecipExp, cPack]
    bv_decide
  exact congrArg (Write.mk dest _) exponent

theorem sqrtWriteMatches (dest : BitVec 7) (exp : BitVec 17) (mantissa : BitVec 64) :
    cSqrt dest exp mantissa = sdmSqrt dest exp mantissa := by
  unfold cSqrt sdmSqrt
  rw [sqrtIndexMatches, sqrtTableMatches]
  generalize sdmSqrtTable (sdmSqrtIndex exp mantissa) = fraction
  have significand : ((0x400 ||| fraction).setWidth 64 <<< 53) =
      ((1 <<< 63) ||| (fraction.setWidth 64 <<< 53)) := by bv_decide
  rw [significand]
  have exponent : (cPack dest false (cSqrtExp exp) 0).hi =
      0xfffe - (exp.setWidth 64 - 0xffff).sshiftRight 1 := by
    simp only [cSqrtExp, cPack]
    bv_decide
  exact congrArg (Write.mk dest _) exponent

end IA64Approximation
