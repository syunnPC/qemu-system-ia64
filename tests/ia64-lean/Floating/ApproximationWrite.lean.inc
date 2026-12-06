/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Approximation

abbrev Registers := BitVec 7 → IA64.Floating.Register

def cCommit (registers : Registers) (written : Write) (index : BitVec 7) :
    IA64.Floating.Register :=
  if written.reg ≤ 1 then registers index
  else if index = written.reg then cSpillResult (written.hi ++ written.lo)
  else registers index

def sdmCommit (registers : Registers) (written : Write) (index : BitVec 7) :
    IA64.Floating.Register :=
  if written.reg = 0 ∨ written.reg = 1 ∨ index ≠ written.reg then registers index
  else IA64.Floating.fill (written.hi ++ written.lo)

theorem spillCommitMatches (registers : Registers) (written : Write) (index : BitVec 7) :
    cCommit registers written index = sdmCommit registers written index := by
  unfold cCommit sdmCommit
  have fixed : written.reg ≤ 1 ↔ written.reg = 0 ∨ written.reg = 1 := by
    generalize written.reg = reg
    bv_decide
  by_cases constant : written.reg = 0 ∨ written.reg = 1
  · rw [if_pos (fixed.mpr constant),
        if_pos (constant.elim Or.inl (fun one => Or.inr (Or.inl one)))]
  · rw [if_neg (fun small => constant (fixed.mp small))]
    by_cases selected : index = written.reg
    · have update : ¬ (written.reg = 0 ∨ written.reg = 1 ∨ index ≠ written.reg) := by
        intro blocked
        rcases blocked with zero | one | other
        · exact constant (Or.inl zero)
        · exact constant (Or.inr one)
        · exact other selected
      rw [if_pos selected, if_neg update, cSpillResult_matches]
    · rw [if_neg selected, if_pos (Or.inr (Or.inr selected))]

theorem reciprocalCommitMatches (registers : Registers) (index dest : BitVec 7)
    (sign : Bool) (num exp : BitVec 17) (mantissa : BitVec 64) (noAssist : ¬ cRecipAssist num exp) :
    cCommit registers (cRecip dest sign exp mantissa) index =
      sdmCommit registers (sdmRecip dest sign exp mantissa) index := by
  rw [recipWriteMatches dest sign exp mantissa (reciprocalAssistRange num exp noAssist)]
  exact spillCommitMatches _ _ _

theorem sqrtCommitMatches (registers : Registers) (index dest : BitVec 7)
    (exp : BitVec 17) (mantissa : BitVec 64) :
    cCommit registers (cSqrt dest exp mantissa) index =
      sdmCommit registers (sdmSqrt dest exp mantissa) index := by
  rw [sqrtWriteMatches]
  exact spillCommitMatches _ _ _

theorem reciprocalApproximationProjection (registers : Registers) (index dest : BitVec 7)
    (sign : Bool) (num exp : BitVec 17) (mantissa : BitVec 64)
    (normal : mantissa.msb = true) (noAssist : ¬ cRecipAssist num exp) :
    let result := cRecip dest sign exp mantissa
    let produced := result.lo.toNat / 2 ^ 53
    cCommit registers result index = sdmCommit registers (sdmRecip dest sign exp mantissa) index ∧
    (biasedOutput result).toNat + exp.toNat = 2 * 65535 - 1 ∧
    (capDen - recipCap) * 2 ^ 74 < capDen * produced * mantissa.toNat ∧
    capDen * produced * mantissa.toNat < (capDen + recipCap) * 2 ^ 74 ∧
    recipCap ^ 1000 * 2 ^ 8886 < capDen ^ 1000 :=
  ⟨reciprocalCommitMatches registers index dest sign num exp mantissa noAssist,
    reciprocalExponentCancellation dest sign exp mantissa (reciprocalAssistRange num exp noAssist),
    (recipProducedRelativeBound dest sign exp mantissa normal).1,
    (recipProducedRelativeBound dest sign exp mantissa normal).2, recipCapBelowPrintedLimit⟩

theorem sqrtApproximationProjection (registers : Registers) (index dest : BitVec 7)
    (exp : BitVec 17) (mantissa : BitVec 64) (normal : mantissa.msb = true) :
    let result := cSqrt dest exp mantissa
    let produced := result.lo.toNat / 2 ^ 53
    let scaled := (2 ^ sqrtParity exp) * produced ^ 2
    cCommit registers result index = sdmCommit registers (sdmSqrt dest exp mantissa) index ∧
    2 * (biasedOutput result).toNat + exp.toNat = 3 * 65535 - 2 + sqrtParity exp ∧
    (capDen - sqrtCap) ^ 2 * 2 ^ 85 < capDen ^ 2 * scaled * mantissa.toNat ∧
    capDen ^ 2 * scaled * mantissa.toNat < (capDen + sqrtCap) ^ 2 * 2 ^ 85 ∧
    sqrtCap ^ 1000 * 2 ^ 8831 < capDen ^ 1000 := by
  intro result produced scaled
  have certificate := sqrtProducedSquaredRelativeBound dest exp mantissa normal
  rw [sqrtParityMatchesAddress exp mantissa] at certificate
  exact ⟨sqrtCommitMatches registers index dest exp mantissa, sqrtExponentCancellation dest exp mantissa,
    certificate.1, certificate.2, sqrtCapBelowPrintedLimit⟩

end IA64Approximation
