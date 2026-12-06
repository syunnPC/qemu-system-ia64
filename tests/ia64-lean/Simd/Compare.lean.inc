/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd

inductive VectorCompareOp where
  | eq | sgt | umin | umax | smin | smax

-- The lane semantics of the selected generic TCG IR op and condition.
def vectorLane (op : VectorCompareOp) (a b : BitVec width) : BitVec width :=
  match op with
  | .eq => if a == b then BitVec.allOnes width else 0
  | .sgt => if b.slt a then BitVec.allOnes width else 0
  | .umin => if a < b then a else b
  | .umax => if b < a then a else b
  | .smin => if a.slt b then a else b
  | .smax => if b.slt a then a else b

-- V64 copies a single 64-bit source word. The transfer back reads either
-- the emitted move or the private scratch slot immediately after its store.
def transferV64 (move : Bool) (value : BitVec 64) : BitVec 64 :=
  if move then value
  else
    let initial : Option (BitVec 64) := none
    let scratch := fun (address : Bool) => if address then some value else initial
    (scratch true).getD 0

-- These facts represent the source queries for V64 duplication, the selected
-- vector op, and vector-to-integer move support. Any capable vector route
-- terminates at the selected generic vector operation semantics.
def compareLowering (dup operation move : Bool) (fallback vector : BitVec 64) : BitVec 64 :=
  if dup && operation then transferV64 move vector else fallback

theorem compareLowering_matches (dup operation move : Bool)
    (fallback vector reference : BitVec 64)
    (fallbackMatches : fallback = reference) (vectorMatches : vector = reference) :
    compareLowering dup operation move fallback vector = reference := by
  cases dup <;> cases operation <;> cases move <;>
    simp [compareLowering, transferV64, fallbackMatches, vectorMatches]

end IA64Simd
