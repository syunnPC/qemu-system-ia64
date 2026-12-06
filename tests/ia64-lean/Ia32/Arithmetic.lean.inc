/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

def arithmeticForm (raw modrm : BitVec 8) (default32 override locked : Bool) : BitVec 16 :=
  let width : BitVec 2 := if default32 != override then 2 else 1
  let memory := modrm.extractLsb' 6 2 != 3
  let extension := modrm.extractLsb' 3 3
  let operandWidth : BitVec 2 := if raw.getLsbD 0 then width else 0
  let direct (op : BitVec 3) (writes : Bool) :=
    let form := raw.extractLsb' 0 3
    if form == 0 || form == 1 then formCode op operandWidth operandWidth 1 2 writes (locked && (!memory || !writes))
    else if form == 2 || form == 3 then formCode op operandWidth operandWidth 2 1 writes locked
    else formCode op operandWidth operandWidth 3 3 writes locked
  if raw ≤ 5 then direct 5 true
  else if 0x28 ≤ raw && raw ≤ 0x2d then direct 6 true
  else if 0x38 ≤ raw && raw ≤ 0x3d then direct 7 false
  else if raw = 0x80 ∨ raw = 0x81 ∨ raw = 0x82 ∨ raw = 0x83 then
    let op : BitVec 3 := if extension = 0 then 5 else if extension = 5 then 6 else if extension = 7 then 7 else 0
    if op = 0 then 0
    else formCode op operandWidth (if raw = 0x81 then width else 0) 1 3 (op != 7) (locked && (!memory || op == 7))
  else 0

theorem arithmeticOperands_matches (raw modrm : BitVec 8) (default32 override locked : Bool) :
    cArithmeticRoute raw modrm (if default32 then 1 else 0) (if override then 1 else 0)
      (if locked then 1 else 0) = arithmeticForm raw modrm default32 override locked := by
  dsimp only [cArithmeticRoute, arithmeticForm, formCode]
  bv_decide

theorem addValue_matches (lhs rhs : BitVec 64) : cAddValue lhs rhs = lhs + rhs := by
  dsimp only [cAddValue]
  bv_decide

theorem subValue_matches (lhs rhs : BitVec 64) : cSubValue lhs rhs = lhs - rhs := by
  dsimp only [cSubValue]
  bv_decide

def arithmeticCarryFlags (subtract : Bool) (lhs rhs : BitVec n) : BitVec 32 :=
  let result := if subtract then lhs - rhs else lhs + rhs
  let wideLhs := lhs.setWidth (n + 1)
  let wideRhs := rhs.setWidth (n + 1)
  let wideResult := if subtract then wideLhs - wideRhs else wideLhs + wideRhs
  let carry := wideResult.getLsbD n
  let lhsLow := lhs.extractLsb' 0 4
  let rhsLow := rhs.extractLsb' 0 4
  let auxiliary := if subtract then decide (lhsLow < rhsLow)
    else ((lhsLow.setWidth 5 : BitVec 5) + rhsLow.setWidth 5).getLsbD 4
  let overflow := (if subtract then lhs.msb != rhs.msb else lhs.msb == rhs.msb) &&
    result.msb != lhs.msb
  (if carry then 1 else 0) ||| (if auxiliary then 16 else 0) ||| (if overflow then 2048 else 0)

theorem addAco8_matches (lhs rhs : BitVec 8) :
    cAddAco8 lhs rhs = arithmeticCarryFlags false lhs rhs := by
  dsimp only [cAddAco8, arithmeticCarryFlags, compute_aco_addb, compute_aco_coutb]
  bv_decide

#print axioms addAco8_matches

theorem subAco8_matches (lhs rhs : BitVec 8) :
    cSubAco8 lhs rhs = arithmeticCarryFlags true lhs rhs := by
  dsimp only [cSubAco8, arithmeticCarryFlags, compute_aco_subb, compute_aco_coutb]
  bv_decide

#print axioms subAco8_matches

theorem addAco16_matches (lhs rhs : BitVec 16) :
    cAddAco16 lhs rhs = arithmeticCarryFlags false lhs rhs := by
  dsimp only [cAddAco16, arithmeticCarryFlags, compute_aco_addw, compute_aco_coutw]
  bv_decide

#print axioms addAco16_matches

theorem subAco16_matches (lhs rhs : BitVec 16) :
    cSubAco16 lhs rhs = arithmeticCarryFlags true lhs rhs := by
  dsimp only [cSubAco16, arithmeticCarryFlags, compute_aco_subw, compute_aco_coutw]
  bv_decide

#print axioms subAco16_matches

theorem addAco32_matches (lhs rhs : BitVec 32) :
    cAddAco32 lhs rhs = arithmeticCarryFlags false lhs rhs := by
  dsimp only [cAddAco32, arithmeticCarryFlags, compute_aco_addl, compute_aco_coutl]
  bv_decide

#print axioms addAco32_matches

theorem subAco32_matches (lhs rhs : BitVec 32) :
    cSubAco32 lhs rhs = arithmeticCarryFlags true lhs rhs := by
  dsimp only [cSubAco32, arithmeticCarryFlags, compute_aco_subl, compute_aco_coutl]
  bv_decide

#print axioms subAco32_matches

#print axioms arithmeticOperands_matches
#print axioms addValue_matches
#print axioms subValue_matches

def packCarry (carry : BitVec 3) : BitVec 32 :=
  0#20 ++ carry.extractLsb' 2 1 ++ 0#6 ++ carry.extractLsb' 1 1 ++ 0#3 ++ carry.extractLsb' 0 1

theorem pszFlags_matches (width : BitVec 2) (result : BitVec 64) (carry : BitVec 3)
    (supported : width < 3) :
    (cPszFlags width result carry).setWidth 32 = packCarry carry ||| widthLogicFlags width result := by
  dsimp only [cPszFlags, packCarry, widthLogicFlags, logicFlags]
  bv_decide

#print axioms pszFlags_matches

end IA64.IA32Logic
