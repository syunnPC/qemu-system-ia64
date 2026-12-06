/- SPDX-License-Identifier: GPL-2.0-or-later -/

/-- QEMU's fill chooses the unique authoritative representation. -/
def cWriteCache (fp : Register) : Source :=
  if sign fp = 0 ∧ exponent fp = cNatExp ∧ significand fp = 0 then .nat
  else if sign fp = 0 ∧ exponent fp = cIntegerExp then .integer (significand fp)
  else if (cCompact fp).getLsbD 64 then .binary ((cCompact fp).extractLsb' 0 64)
  else .extended fp

def cSpillResult (raw : BitVec 128) : Register := sourceValue (cWriteCache (cFill raw))

theorem compact_roundtrip (fp : Register) (ok : (compact fp).getLsbD 64 = true) :
    load64 ((compact fp).extractLsb' 0 64) = fp := by
  dsimp only [compact, load64, load, store64, store, sign, exponent, significand] at *
  bv_decide

theorem cWriteCache_matches (fp : Register) : sourceValue (cWriteCache fp) = fp := by
  unfold cWriteCache
  split <;> rename_i nat
  · dsimp only [sourceValue, natVal, cNatExp, sign, exponent, significand] at *
    bv_decide
  · split <;> rename_i integer
    · dsimp only [sourceValue, integerRegister, cIntegerExp, sign, exponent, significand] at *
      bv_decide
    · rw [compactBits]
      split <;> rename_i compactOK
      · exact compact_roundtrip fp compactOK
      · rfl

theorem cSpillResult_matches (bits : BitVec 128) : cSpillResult bits = fill bits := by
  exact (cWriteCache_matches _).trans (fillBits _)
