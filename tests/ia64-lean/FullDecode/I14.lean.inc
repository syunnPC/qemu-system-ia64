/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FullDecodeSpec.I14

def slot (s : BitVec 1) (lengthCode : BitVec 6) (r3 : BitVec 7)
    (positionCode : BitVec 6) (ignored : BitVec 1) (r1 : BitVec 7)
    (qp : BitVec 6) : Slot :=
  5#4 ++ s ++ 3#2 ++ 1#1 ++ lengthCode ++ r3 ++ positionCode ++ ignored ++ r1 ++ qp

theorem encoding (raw : Slot) :
    iBitfieldEncoding .i14 raw ↔
      raw.extractLsb' 37 4 = 5#4 ∧ raw.extractLsb' 33 3 = 7#3 := by
  unfold iBitfieldEncoding
  bv_decide

theorem fields (s : BitVec 1) (lengthCode : BitVec 6) (r3 : BitVec 7)
    (positionCode : BitVec 6) (ignored : BitVec 1) (r1 : BitVec 7)
    (qp : BitVec 6) :
    let raw := slot s lengthCode r3 positionCode ignored r1 qp
    iBitfieldEncoding .i14 raw ∧
      raw.extractLsb' 6 7 = r1 ∧ raw.extractLsb' 20 7 = r3 ∧
      raw.extractLsb' 0 6 = qp ∧
      (bitfieldImm .i14 raw).extractLsb' 0 6 = 63#6 - positionCode ∧
      (bitfieldImm .i14 raw).extractLsb' 6 7 = lengthCode.zeroExtend 7 + 1#7 ∧
      ((bitfieldImm .i14 raw).extractLsb' 13 1).signExtend 64 = s.signExtend 64 := by
  unfold slot iBitfieldEncoding bitfieldImm packBitfield
  bv_decide

end FullDecodeSpec.I14
