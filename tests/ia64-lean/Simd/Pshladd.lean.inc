/- SPDX-License-Identifier: GPL-2.0-or-later -/

set_option maxHeartbeats 2000000
namespace Pshladd

-- Intel Itanium SDM 2.3, Volume 3, p. 3:223.
def saturate (v : BitVec 19) : BitVec 16 :=
  if v.slt (-32768 : BitVec 19) then 0x8000
  else if (32767 : BitVec 19).slt v then 0x7fff
  else v.truncate 16

def specLane (count : Nat) (x y : BitVec 16) : BitVec 16 :=
  let shifted := x.signExtend 19 <<< count
  if shifted.slt (-32768 : BitVec 19) ||
      (32767 : BitVec 19).slt shifted then saturate shifted
  else saturate (shifted + y.signExtend 19)

-- The vector TCG lowering applies these operations to each lane.
def satAdd (x y : BitVec 16) : BitVec 16 :=
  saturate (x.signExtend 19 + y.signExtend 19)

def double (x : BitVec 16) : BitVec 16 := satAdd x x

def cmpMask (x y : BitVec 16) : BitVec 16 :=
  if x == y then 0xffff else 0

def bitSelect (mask yes no : BitVec 16) : BitVec 16 :=
  (mask &&& yes) ||| ((~~~mask) &&& no)

def vectorLane (count : Nat) (x y : BitVec 16) : BitVec 16 :=
  let shifted := Nat.repeat double count x
  let recovered := shifted.sshiftRight count
  bitSelect (cmpMask recovered x) (satAdd shifted y) shifted

theorem selectComparison (x y yes no : BitVec 16) :
    bitSelect (cmpMask x y) yes no = (if x == y then yes else no) := by
  unfold bitSelect cmpMask
  bv_decide

def inRange (v : BitVec 19) : Bool :=
  !(v.slt (-32768 : BitVec 19) || (32767 : BitVec 19).slt v)

def vectorShift (count : Nat) (x : BitVec 16) : BitVec 16 × Bool :=
  let shifted := Nat.repeat double count x
  (shifted, shifted.sshiftRight count == x)

theorem shiftCount1 (x : BitVec 16) :
    vectorShift 1 x = (saturate (x.signExtend 19 <<< 1), inRange (x.signExtend 19 <<< 1)) := by
  apply Prod.ext <;> simp only [vectorShift, Nat.repeat, Prod.fst, Prod.snd]
  all_goals unfold double satAdd saturate
  all_goals try unfold inRange
  all_goals bv_decide

theorem shiftCount2 (x : BitVec 16) :
    vectorShift 2 x = (saturate (x.signExtend 19 <<< 2), inRange (x.signExtend 19 <<< 2)) := by
  apply Prod.ext <;> simp only [vectorShift, Nat.repeat, Prod.fst, Prod.snd]
  all_goals unfold double satAdd saturate
  all_goals try unfold inRange
  all_goals bv_decide

theorem shiftCount3 (x : BitVec 16) :
    vectorShift 3 x = (saturate (x.signExtend 19 <<< 3), inRange (x.signExtend 19 <<< 3)) := by
  apply Prod.ext <;> simp only [vectorShift, Nat.repeat, Prod.fst, Prod.snd]
  all_goals unfold double satAdd saturate
  all_goals try unfold inRange
  all_goals bv_decide

theorem shiftAllLegalCounts {count : Nat} (h₁ : 1 ≤ count) (h₃ : count ≤ 3)
    (x : BitVec 16) :
    vectorShift count x =
      (saturate (x.signExtend 19 <<< count), inRange (x.signExtend 19 <<< count)) := by
  have h : count = 1 ∨ count = 2 ∨ count = 3 := by omega
  rcases h with rfl | rfl | rfl
  · exact shiftCount1 x
  · exact shiftCount2 x
  · exact shiftCount3 x

theorem finish (shifted : BitVec 19) (y : BitVec 16) :
    (if inRange shifted then satAdd (saturate shifted) y else saturate shifted) =
    (if shifted.slt (-32768 : BitVec 19) || (32767 : BitVec 19).slt shifted
      then saturate shifted
      else saturate (shifted + y.signExtend 19)) := by
  unfold inRange satAdd saturate
  bv_decide

theorem vectorAllLegalCounts {count : Nat} (h₁ : 1 ≤ count) (h₃ : count ≤ 3)
    (x y : BitVec 16) : vectorLane count x y = specLane count x y := by
  unfold vectorLane
  rw [selectComparison]
  change (if (vectorShift count x).2 then satAdd (vectorShift count x).1 y
    else (vectorShift count x).1) = _
  rw [shiftAllLegalCounts h₁ h₃]
  exact finish _ _

def packed (lane : BitVec 16 → BitVec 16 → BitVec 16) (x y : BitVec 64) :
    BitVec 64 :=
  lane (x.extractLsb' 48 16) (y.extractLsb' 48 16) ++
  lane (x.extractLsb' 32 16) (y.extractLsb' 32 16) ++
  lane (x.extractLsb' 16 16) (y.extractLsb' 16 16) ++
  lane (x.extractLsb' 0 16) (y.extractLsb' 0 16)

theorem vectorPacked {count : Nat} (h₁ : 1 ≤ count) (h₃ : count ≤ 3)
    (x y : BitVec 64) :
    packed (vectorLane count) x y = packed (specLane count) x y := by
  simp only [packed, vectorAllLegalCounts h₁ h₃]


end Pshladd
