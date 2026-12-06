/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64SetfPublication

/-- Normal and signed-zero arms of `ia64_gen_fr_mov_s`. The slow helper
is selected for other encodings. -/
def cSingleFastValue (value : BitVec 32) : Option (BitVec 64) :=
  let input := value.zeroExtend 64
  let sign := ((input >>> 31#64) &&& 1#64) <<< 63#64
  let magnitude := input &&& 0x7fffffff#64
  let exponentMinusOne := (magnitude >>> 23#64) - 1
  if magnitude = 0 then some sign
  else if exponentMinusOne > 253 then none
  else some (sign ||| ((magnitude <<< 29#64) + (0x380#64 <<< 52#64)))

/-- A signed binary32 zero or normal is represented exactly in binary64.
The exponent bias difference is 1023 - 127. -/
def singleFastValueSpec (raw : BitVec 32) : Option (BitVec 64) :=
  let sign := raw.extractLsb' 31 1
  let exponent := raw.extractLsb' 23 8
  let fraction := raw.extractLsb' 0 23
  if exponent = 0 then
    if fraction = 0 then some (sign ++ 0#63) else none
  else if exponent = 255 then none
  else some (sign ++ (exponent.zeroExtend 11 + 896) ++ fraction ++ 0#29)

theorem singleFastValue_matches (raw : BitVec 32) :
    cSingleFastValue raw = singleFastValueSpec raw := by
  unfold cSingleFastValue singleFastValueSpec
  dsimp only []
  have zero : raw.zeroExtend 64 &&& 0x7fffffff#64 = 0 ↔
      raw.extractLsb' 23 8 = 0 ∧ raw.extractLsb' 0 23 = 0 := by bv_decide
  have slow : (raw.zeroExtend 64 &&& 0x7fffffff#64) >>> 23#64 - 1 > 253 ↔
      raw.extractLsb' 23 8 = 0 ∨ raw.extractLsb' 23 8 = 255 := by bv_decide
  have sign : (((raw.zeroExtend 64 >>> 31#64) &&& 1#64) <<< 63#64) =
      raw.extractLsb' 31 1 ++ 0#63 := by bv_decide
  have body : raw.extractLsb' 23 8 ≠ 255 →
      (((raw.zeroExtend 64 >>> 31#64) &&& 1#64) <<< 63#64) |||
        (((raw.zeroExtend 64 &&& 0x7fffffff#64) <<< 29#64) + (0x380#64 <<< 52#64)) =
        raw.extractLsb' 31 1 ++ ((raw.extractLsb' 23 8).zeroExtend 11 + 896) ++
          raw.extractLsb' 0 23 ++ 0#29 := by bv_decide
  by_cases exp0 : raw.extractLsb' 23 8 = 0
  · by_cases fraction0 : raw.extractLsb' 0 23 = 0
    · rw [if_pos (zero.mpr ⟨exp0, fraction0⟩), if_pos exp0, if_pos fraction0, sign]
    · rw [if_neg (fun h => fraction0 (zero.mp h).2), if_pos (slow.mpr (.inl exp0)),
        if_pos exp0, if_neg fraction0]
  · have nonzero : raw.zeroExtend 64 &&& 0x7fffffff#64 ≠ 0 := fun z => exp0 (zero.mp z).1
    by_cases exp255 : raw.extractLsb' 23 8 = 255
    · rw [if_neg nonzero, if_pos (slow.mpr (.inr exp255)), if_neg exp0, if_pos exp255]
    · rw [if_neg nonzero, if_neg (fun h => (slow.mp h).elim exp0 exp255), if_neg exp0,
        if_neg exp255, body exp255]

end IA64SetfPublication
