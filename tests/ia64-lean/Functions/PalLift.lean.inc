/- SPDX-License-Identifier: GPL-2.0-or-later -/

def cPalWidth (bytes : Word) : Bool := decide (bytes = 1 ∨ bytes = 2 ∨ bytes = 4 ∨ bytes = 8)

def cPalArgsZero (a b c : Word) : Bool := decide (a = 0 ∧ b = 0 ∧ c = 0)

def cPalUnsupported (regs : Nat → Word) (reg : Nat) : Word :=
  if reg = 11 then 0
  else if reg = 10 then 0
  else if reg = 9 then 0
  else if reg = 8 then @PAL_STATUS_NOT_IMPLEMENTED@
  else regs reg

def cGrNaT (lo hi : Word) (reg : BitVec 32) : Bool :=
  if reg = 0 then false
  else
    let chunk := if reg / 64 = 0 then lo else hi
    ((chunk >>> (reg % 64).zeroExtend 64) &&& 1) != 0

-- Both routines use a two-word backing bitmap. A valid array index is a
-- precondition for C's subscript expression. Register zero returns early.
def cPutGrNaT (lo hi : Word) (reg : BitVec 32) (value : Bool) : BitVec 128 :=
  if reg = 0 then hi ++ lo
  else
    let bit := (1 : Word) <<< (reg % 64).zeroExtend 64
    let set (old : Word) := if value then old ||| bit else old &&& ~~~bit
    if reg / 64 = 0 then hi ++ set lo else set hi ++ lo

def cPalClearsTags (tags : BitVec 128) : BitVec 128 :=
  (List.range' 8 4).foldl
    (fun t i => cPutGrNaT (t.extractLsb' 0 64) (t.extractLsb' 64 64) (BitVec.ofNat 32 i) false) tags

def cPalRoutesDefault (index : Word) : Bool := !(@PAL_DISPATCH_CASES@).contains index

def cPalPopsFrame (index : Word) : Bool := (index &&& 0x100) != 0

def cPalDrainStatus (a b c : Word) : Word :=
  if cPalArgsZero a b c then @PAL_STATUS_SUCCESS@ else @PAL_STATUS_INVALID_ARGUMENT@

def cPalCacheStatus (level kind restrict : Word) : Word :=
  if level ≠ 0xffffffffffffffff ∧ (3 ≤ level ∨ kind < 1 ∨ 3 < kind ∨ 1 < restrict)
  then @PAL_STATUS_INVALID_ARGUMENT@ else @PAL_STATUS_SUCCESS@

def cReturnStatus (regs : RegisterFile) (status : Word) (reg : Nat) : Word :=
  if reg = 11 then 0 else if reg = 10 then 0 else if reg = 9 then 0
  else if reg = 8 then status else regs reg

def cPalMcDrain (regs : RegisterFile) : RegisterFile :=
  cReturnStatus regs (cPalDrainStatus (regs 29) (regs 30) (regs 31))

def cPalCacheInit (regs : RegisterFile) : RegisterFile :=
  cReturnStatus regs (cPalCacheStatus (regs 29) (regs 30) (regs 31))
