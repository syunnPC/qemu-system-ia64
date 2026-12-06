/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

def scalarWidth (width : BitVec 2) (value : BitVec 64) : BitVec 64 :=
  if width = 0 then (value.extractLsb' 0 8).setWidth 64
  else if width = 1 then (value.extractLsb' 0 16).setWidth 64
  else (value.extractLsb' 0 32).setWidth 64

def logicResult (operation : BitVec 3) (lhs rhs : BitVec 64) : BitVec 64 :=
  if operation = 2 then lhs ||| rhs
  else if operation = 3 then lhs ^^^ rhs
  else lhs &&& rhs

def emittedLogicResult (operation : BitVec 3) (lhs rhs : BitVec 64) (sameRegister : Bool) : BitVec 64 :=
  if operation = 2 then cOrValue lhs rhs
  else if operation = 3 then cXorValue lhs rhs (if sameRegister then 1 else 0)
  else cAndValue lhs rhs

def logicWriteback (operation : BitVec 3) (width : BitVec 2) (dst : BitVec 3)
    (prior result : BitVec 64) : BitVec 64 :=
  if operation = 4 then prior else cRegisterWrite width dst prior result

-- Resolved legacy register bank cells. Equal register selectors refer to the same cell.
theorem registerRegisterResult_matches (operation : BitVec 3) (width : BitVec 2)
    (lhs rhs : BitVec 3) (left right : BitVec 64) (sameCell : lhs = rhs → left = right) :
    scalarWidth width (emittedLogicResult operation
      (cRegisterRead width lhs left) (cRegisterRead width rhs right) (lhs == rhs)) =
    logicResult operation (registerValue width lhs left) (registerValue width rhs right) := by
  simp only [emittedLogicResult, logicResult, orValue_matches, xorValue_matches, andValue_matches]
  dsimp only [scalarWidth, cRegisterRead, registerValue, highByte]
  bv_decide

-- I is decoded at its own width. 0x83 therefore sign-extends its imm8 before
-- the selected 16- or 32-bit operation.
theorem registerImmediateResult_matches (operation : BitVec 3) (width immediateWidth : BitVec 2)
    (lhs : BitVec 3) (left : BitVec 64) (encoded : BitVec 32) (supported : immediateWidth < 3) :
    scalarWidth width (emittedLogicResult operation
      (cRegisterRead width lhs left) (cImmediate immediateWidth encoded) false) =
    scalarWidth width (logicResult operation
      (registerValue width lhs left) (immediateValue immediateWidth encoded)) := by
  rw [immediate_matches _ _ supported]
  simp only [emittedLogicResult, logicResult, orValue_matches, xorValue_matches, andValue_matches]
  dsimp only [scalarWidth, cRegisterRead, registerValue, highByte]
  bv_decide

-- Memory data carries only its scalar lane. These equalities start after the
-- data access and apply whether that access is a source or a separate RMW load.
theorem registerMemoryResult_matches (operation : BitVec 3) (width : BitVec 2)
    (reg : BitVec 3) (cell memory : BitVec 64) (registerLeft : Bool) :
    scalarWidth width (emittedLogicResult operation
      (if registerLeft then cRegisterRead width reg cell else memory)
      (if registerLeft then memory else cRegisterRead width reg cell) false) =
    if registerLeft then logicResult operation (registerValue width reg cell) (scalarWidth width memory)
    else logicResult operation (scalarWidth width memory) (registerValue width reg cell) := by
  simp only [emittedLogicResult, logicResult, orValue_matches, xorValue_matches, andValue_matches]
  dsimp only [scalarWidth, cRegisterRead, registerValue, highByte]
  bv_decide

theorem memoryImmediateResult_matches (operation : BitVec 3) (width immediateWidth : BitVec 2)
    (memory : BitVec 64) (encoded : BitVec 32) (supported : immediateWidth < 3) :
    scalarWidth width
      (emittedLogicResult operation memory (cImmediate immediateWidth encoded) false) =
    scalarWidth width (logicResult operation (scalarWidth width memory)
      (immediateValue immediateWidth encoded)) := by
  rw [immediate_matches _ _ supported]
  simp only [emittedLogicResult, logicResult, orValue_matches, xorValue_matches, andValue_matches]
  dsimp only [scalarWidth]
  bv_decide

theorem logicalRegisterWriteback_matches (operation : BitVec 3) (width : BitVec 2)
    (dst : BitVec 3) (prior result : BitVec 64) :
    logicWriteback operation width dst prior result =
      if operation = 4 then prior else writeRegister width dst prior (scalarWidth width result) := by
  simp only [logicWriteback, registerWrite_matches]
  dsimp only [scalarWidth, writeRegister, highByte]
  bv_decide

#print axioms registerRegisterResult_matches
#print axioms registerImmediateResult_matches
#print axioms registerMemoryResult_matches
#print axioms memoryImmediateResult_matches
#print axioms logicalRegisterWriteback_matches

theorem lockedAndValue_matches (width : BitVec 2) (old operand : BitVec 64) (parallel : Bool)
    (supported : width < 3) :
    cLockedAnd width old operand (if parallel then 1 else 0) =
      scalarWidth width (old &&& operand) := by
  dsimp only [cLockedAnd, scalarWidth]
  bv_decide

#print axioms lockedAndValue_matches

theorem lockedOrValue_matches (width : BitVec 2) (old operand : BitVec 64) (parallel : Bool)
    (supported : width < 3) :
    cLockedOr width old operand (if parallel then 1 else 0) =
      scalarWidth width (old ||| operand) := by
  dsimp only [cLockedOr, scalarWidth]
  bv_decide

#print axioms lockedOrValue_matches

theorem lockedXorValue_matches (width : BitVec 2) (old operand : BitVec 64) (parallel : Bool)
    (supported : width < 3) :
    cLockedXor width old operand (if parallel then 1 else 0) =
      scalarWidth width (old ^^^ operand) := by
  dsimp only [cLockedXor, scalarWidth]
  bv_decide

#print axioms lockedXorValue_matches

def completeLogicFlags (width : BitVec 2) (raw : BitVec 32) (result : BitVec 64) : BitVec 32 :=
  cCompleteEflags (IA64.IA32Bridge.cFlagsLeave
    (IA64.IA32Bridge.cFlagRebuild (IA64.IA32Bridge.cFlagOrdinary raw)
      ((cLogicFlags width result).setWidth 32) (IA64.IA32Bridge.cFlagDirection raw)) &&& 0x003f7fd7)

theorem completeLogicFlags_matches (width : BitVec 2) (raw : BitVec 32) (result : BitVec 64)
    (supported : width < 3) :
    completeLogicFlags width raw result =
      (raw &&& 0x003e7702) ||| widthLogicFlags width result ||| 2 := by
  unfold completeLogicFlags
  rw [bridgeLogicFlags_match _ _ _ supported, completeEflags_matches]
  dsimp only [widthLogicFlags, logicFlags]
  bv_decide

def cCompleteLogicRegister (operation : BitVec 3) (width : BitVec 2) (dst : BitVec 3)
    (prior result : BitVec 64) (flags : BitVec 32) (pc base : BitVec 64) :
    BitVec 64 × BitVec 32 × BitVec 32 :=
  (logicWriteback operation width dst prior result, completeLogicFlags width flags result,
   cCompleteIP base ((cAbsoluteEip pc base).setWidth 64))

theorem completeLogicRegister_matches (operation : BitVec 3) (width : BitVec 2) (dst : BitVec 3)
    (prior result : BitVec 64) (flags : BitVec 32) (pc base : BitVec 64) (supported : width < 3) :
    cCompleteLogicRegister operation width dst prior result flags pc base =
      ((if operation = 4 then prior else writeRegister width dst prior (scalarWidth width result)),
       (flags &&& 0x003e7702) ||| widthLogicFlags width result ||| 2,
       pc.setWidth 32) := by
  unfold cCompleteLogicRegister
  rw [logicalRegisterWriteback_matches, completeLogicFlags_matches _ _ _ supported,
      completionLinearIp_matches]

#print axioms completeLogicFlags_matches
#print axioms completeLogicRegister_matches

end IA64.IA32Logic
