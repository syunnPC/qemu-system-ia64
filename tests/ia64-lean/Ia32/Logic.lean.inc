/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic
set_option maxRecDepth 16384
set_option maxHeartbeats 0

-- The defined arithmetic flags are CF/PF/ZF/SF/OF. AF is undefined for
-- the scalar logic instructions. Other EFLAG fields are preserved.
def logicFlags (result : BitVec n) : BitVec 32 :=
  let byte := result.extractLsb' 0 8
  let odd := byte.getLsbD 0 ^^ byte.getLsbD 1 ^^ byte.getLsbD 2 ^^ byte.getLsbD 3 ^^
    byte.getLsbD 4 ^^ byte.getLsbD 5 ^^ byte.getLsbD 6 ^^ byte.getLsbD 7
  (if odd then 0 else 4) ||| (if result = 0 then 64 else 0) |||
    (if result.msb then 128 else 0)

def widthLogicFlags (width : BitVec 2) (result : BitVec 64) : BitVec 32 :=
  if width = 0 then logicFlags (result.extractLsb' 0 8)
  else if width = 1 then logicFlags (result.extractLsb' 0 16)
  else logicFlags (result.extractLsb' 0 32)

def formCode (op : BitVec 3) (destWidth srcWidth dest src : BitVec 2)
    (writes illegalLock : Bool) : BitVec 16 :=
  (0#3 ++ (if illegalLock then 1#1 else 0#1) ++ (if writes then 1#1 else 0#1) ++
    src ++ dest ++ srcWidth ++ destWidth ++ op)

def logicForm (raw modrm : BitVec 8) (default32 override locked : Bool) : BitVec 16 :=
  let width : BitVec 2 := if default32 != override then 2 else 1
  let memory := modrm.extractLsb' 6 2 != 3
  let extension := modrm.extractLsb' 3 3
  let operandWidth : BitVec 2 := if raw.getLsbD 0 then width else 0
  let direct (op : BitVec 3) (form : BitVec 3) :=
    if form == 0 || form == 1 then formCode op operandWidth operandWidth 1 2 true (locked && !memory)
    else if form == 2 || form == 3 then formCode op operandWidth operandWidth 2 1 true locked
    else formCode op operandWidth operandWidth 3 3 true locked
  if 0x08 ≤ raw && raw ≤ 0x0d then direct 2 (raw.extractLsb' 0 3)
  else if 0x20 ≤ raw && raw ≤ 0x25 then direct 1 (raw.extractLsb' 0 3)
  else if 0x30 ≤ raw && raw ≤ 0x35 then direct 3 (raw.extractLsb' 0 3)
  else if raw = 0x84 ∨ raw = 0x85 then formCode 4 operandWidth operandWidth 1 2 false locked
  else if raw = 0xa8 ∨ raw = 0xa9 then formCode 4 operandWidth operandWidth 3 3 false locked
  else if (raw = 0xf6 ∨ raw = 0xf7) ∧ extension = 0 then
    formCode 4 operandWidth operandWidth 1 3 false locked
  else if raw = 0x80 ∨ raw = 0x81 ∨ raw = 0x82 ∨ raw = 0x83 then
    let op : BitVec 3 := if extension = 4 then 1 else if extension = 1 then 2 else if extension = 6 then 3 else 0
    if op = 0 then 0
    else formCode op operandWidth (if raw = 0x81 then width else 0) 1 3 true (locked && !memory)
  else 0

-- SDM Vol. 4 uses 8/16/32-bit destinations. The flag materialization
-- must apply the operation's width even when unused TCG bits are nonzero.
theorem lazyFlags_match (width : BitVec 2) (result : BitVec 64) (supported : width < 3) :
    (cLogicFlags width result).setWidth 32 &&& 0x8c5 = widthLogicFlags width result := by
  dsimp only [cLogicFlags, widthLogicFlags, logicFlags]
  bv_decide

theorem rootAndGroup_match (raw modrm : BitVec 8) (default32 override locked : Bool) :
    cLogicRoute raw modrm (if default32 then 1 else 0) (if override then 1 else 0)
      (if locked then 1 else 0) = logicForm raw modrm default32 override locked := by
  dsimp only [cLogicRoute, logicForm, formCode]
  bv_decide

theorem andValue_matches (lhs rhs : BitVec 64) :
    cAndValue lhs rhs = lhs &&& rhs := by
  dsimp only [cAndValue]
  bv_decide

theorem orValue_matches (lhs rhs : BitVec 64) :
    cOrValue lhs rhs = lhs ||| rhs := by
  dsimp only [cOrValue]
  bv_decide

theorem xorValue_matches (lhs rhs : BitVec 64) (sameRegister : Bool) :
    cXorValue lhs rhs (if sameRegister then 1 else 0) =
      (if sameRegister then 0 else lhs ^^^ rhs) := by
  dsimp only [cXorValue]
  bv_decide

theorem bridgeLogicFlags_match (width : BitVec 2) (raw : BitVec 32) (result : BitVec 64)
    (supported : width < 3) :
    IA64.IA32Bridge.cFlagsLeave
      (IA64.IA32Bridge.cFlagRebuild (IA64.IA32Bridge.cFlagOrdinary raw)
        ((cLogicFlags width result).setWidth 32) (IA64.IA32Bridge.cFlagDirection raw)) &&& 0x003f7fd7 =
      (raw &&& 0x003f7702) ||| widthLogicFlags width result ||| 2 := by
  dsimp only [IA64.IA32Bridge.cFlagsLeave, IA64.IA32Bridge.cFlagRebuild,
    IA64.IA32Bridge.cFlagOrdinary, IA64.IA32Bridge.cFlagDirection,
    cLogicFlags, widthLogicFlags, logicFlags]
  bv_decide

#print axioms lazyFlags_match
#print axioms rootAndGroup_match
#print axioms andValue_matches
#print axioms orValue_matches
#print axioms xorValue_matches
#print axioms bridgeLogicFlags_match

end IA64.IA32Logic
