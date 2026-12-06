/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

-- These are the operands of the dirty-word OR-immediate generator call.
inductive DirtyOp where
  | ori (destination source : Nat) (mask : BitVec 64)
  deriving DecidableEq

def dirtyOpsSpec (reg : IA64Tcg.Reg) (known : Option (Nat → BitVec 64)) : List DirtyOp :=
  if 32 ≤ reg.val then
    let stackedIndex := reg.val - 32
    let word := stackedIndex / 64
    let position := stackedIndex % 64
    let alreadyRecorded := (known.getD fun _ => 0) word |>.getLsbD position
    if alreadyRecorded then [] else [.ori word word ((1 : BitVec 64) <<< position)]
  else []

end IA64Alu
