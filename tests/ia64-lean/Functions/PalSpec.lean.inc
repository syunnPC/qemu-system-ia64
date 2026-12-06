/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- SDM Vol. 2 PAL general-register convention and common status values.
def unsupportedResults (regs : Nat → Word) (reg : Nat) : Word :=
  if reg = 8 then -1 else if 9 ≤ reg ∧ reg ≤ 11 then 0 else regs reg

def defaultStatusTags (tags : BitVec 128) : BitVec 128 :=
  tags.extractLsb' 12 116 ++ (0 : BitVec 4) ++ tags.extractLsb' 0 8

def staticArgumentsZero (a b c : Word) : Bool := decide ((a ||| b ||| c) = 0)

def validIoWidth (bytes : Word) : Bool :=
  decide (0 < bytes ∧ bytes ≤ 8 ∧ bytes &&& (bytes - 1) = 0)

def grNaT (tags : BitVec 128) (reg : BitVec 32) : Bool :=
  decide (0 < reg) && (tags >>> reg.zeroExtend 128).getLsbD 0

def putGrNaT (tags : BitVec 128) (reg : BitVec 32) (value : Bool) : BitVec 128 :=
  if 0 < reg then
    let bit := (1 : BitVec 128) <<< reg.zeroExtend 128
    (tags &&& ~~~bit) ||| (if value then bit else 0)
  else tags

-- SDM Vol. 2 tables 11-50 through 11-55 list these procedures as optional.
def staticDefaultIndices : List Word := [44, 45, 48, 49, 50, 51]
def stackedDefaultIndices : List Word :=
  [259, 260, 262, 263, 265, 266, 267, 268, 269, 270, 271, 272, 276, 277]

end FunctionSpec

namespace FunctionSpec

def palStatusWords (file : Nat → Word) (status : Word) (reg : Nat) : Word :=
  if reg = 8 then status else if 9 ≤ reg ∧ reg ≤ 11 then 0 else file reg

def drainStatus (arg1 arg2 arg3 : Word) : Word :=
  if arg1 = 0 ∧ arg2 = 0 ∧ arg3 = 0 then 0 else -2

-- SDM Vol. 2 Tables 11-70 and 11-71, with the three levels advertised
-- by this model. With no modeled cache contents there are no collateral
-- invalidations to reject when the caller requests isolation.
def cacheInitStatus (level kind restrict : Word) : Word :=
  if level = -1 ∨ (level < 3 ∧ (kind = 1 ∨ kind = 2 ∨ kind = 3) ∧ restrict ≤ 1)
  then 0 else -2

end FunctionSpec
