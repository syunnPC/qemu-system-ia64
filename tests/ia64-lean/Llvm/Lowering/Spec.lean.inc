/- SPDX-License-Identifier: GPL-2.0-or-later -/

-- NOP has no operands to read and leaves the register and memory state
-- unchanged. The slot frontend accepts both defined and ignored NOPs.
def nopEligible (input : GuardInput) : Bool :=
  requireNop input && guardEntry input

-- The stacked frame begins with r32. Its required size is the number
-- of stacked register numbers up to and including the accessed register.
-- The 8-bit result also exposes the C conversion for non-decoder inputs.
def requiredFrame (reg : BitVec 32) (sof : BitVec 8) : BitVec 8 :=
  let needed := if reg < 32 then 0 else reg - 32 + 1
  if sof.zeroExtend 32 < needed then needed.truncate 8 else sof

-- The selection mask describes which old cached values are replaced by the
-- incoming SSA value. All other cached SSA values retain their identity.
structure GRWriteState where
  replaceCache : BitVec 128
  written : BitVec 128
  dirtyLo : BitVec 64
  dirtyHi : BitVec 64
  requiredSof : BitVec 8

def grWriteMask (reg : BitVec 7) : BitVec 128 := 1#128 <<< reg

def dirtyAfterWrite (reg : BitVec 7) (lo hi : BitVec 64) : BitVec 128 :=
  let previous := hi ++ lo
  if reg < 32 then previous
  else previous ||| (1#128 <<< (reg - 32#7))

def writeGr (reg : BitVec 7) (sof : BitVec 8) (written : BitVec 128)
    (dirtyLo dirtyHi : BitVec 64) : GRWriteState :=
  let selected := grWriteMask reg
  let dirty := dirtyAfterWrite reg dirtyLo dirtyHi
  ⟨selected, written ||| selected, dirty.truncate 64, dirty.extractLsb' 64 64,
   requiredFrame (reg.zeroExtend 32) sof⟩
