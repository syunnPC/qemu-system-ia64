/- SPDX-License-Identifier: GPL-2.0-or-later -/

-- Intel SDM Vol. 3, PMPY, p. 3:213. A product of two signed 16-bit
-- operands fits in the C helper's signed 32-bit temporary.
private def cPmpyLane (n : Nat) (a b : BitVec 64) : BitVec 32 :=
  (((a >>> n).extractLsb' 0 16).signExtend 32) *
    (((b >>> n).extractLsb' 0 16).signExtend 32)

def tcgPmpy2 (right : Bool) (a b : BitVec 64) : BitVec 64 :=
  let n := if right then 0 else 16
  ((cPmpyLane n a b).zeroExtend 64) |||
    (((cPmpyLane (n + 32) a b).zeroExtend 64) <<< (32 : Nat))

def sdmPmpy2 (right : Bool) (a b : BitVec 64) : BitVec 64 :=
  let n := if right then 0 else 16
  let product (index : Nat) :=
    ((a.extractLsb' index 16).signExtend 32) *
    ((b.extractLsb' index 16).signExtend 32)
  product (n + 32) ++ product n

private theorem slice_mul (n : Nat) (a b : BitVec 64) :
    cPmpyLane n a b =
      ((a.extractLsb' n 16).signExtend 32) * ((b.extractLsb' n 16).signExtend 32) := by
  rfl

theorem pmpy2_matches (right : Bool) (a b : BitVec 64) :
    tcgPmpy2 right a b = sdmPmpy2 right a b := by
  unfold tcgPmpy2 sdmPmpy2
  simp only [slice_mul]
  generalize ((if right then 0 else 16) : Nat) = n
  generalize (a.extractLsb' n 16).signExtend 32 * (b.extractLsb' n 16).signExtend 32 = lo
  generalize (a.extractLsb' (n + 32) 16).signExtend 32 * (b.extractLsb' (n + 32) 16).signExtend 32 = hi
  bv_decide

-- SDM Vol. 3, PMPYSHR, pp. 3:214–215 and Table 2-46.
def PmpyShiftCount (count : BitVec 64) : Prop :=
  count = 0 ∨ count = 7 ∨ count = 15 ∨ count = 16

private def signedProduct64 (x y : BitVec 16) : BitVec 64 :=
  x.signExtend 64 * y.signExtend 64

private def unsignedProduct64 (x y : BitVec 16) : BitVec 64 :=
  x.zeroExtend 64 * y.zeroExtend 64

private def sdmProduct32 (signed : Bool) (x y : BitVec 16) : BitVec 32 :=
  if signed then x.signExtend 32 * y.signExtend 32
  else x.zeroExtend 32 * y.zeroExtend 32

private theorem productLow32 (signed : Bool) (x y : BitVec 16) :
    ((if signed then signedProduct64 x y else unsignedProduct64 x y).setWidth 32) =
      sdmProduct32 signed x y := by
  have dropSign (z : BitVec 16) : (z.signExtend 64).setWidth 32 = z.signExtend 32 := by bv_decide
  cases signed <;>
    simp [signedProduct64, unsignedProduct64, sdmProduct32, BitVec.setWidth_mul,
      dropSign]

private theorem shiftProduct (count : BitVec 64) (signed : Bool) (p : BitVec 64)
    (valid : PmpyShiftCount count) :
    (if signed then p.sshiftRight (count.extractLsb' 0 32).toNat
     else p >>> (count.extractLsb' 0 32).toNat).extractLsb' 0 16 =
      (p.setWidth 32).extractLsb' count.toNat 16 := by
  rcases valid with rfl | rfl | rfl | rfl <;> cases signed <;> bv_decide

private def cPmpyShiftLane (signed : Bool) (count : BitVec 64)
    (x y : BitVec 16) : BitVec 64 :=
  let product := if signed then signedProduct64 x y else unsignedProduct64 x y
  let shift := (count.extractLsb' 0 32).toNat
  (if signed then product.sshiftRight shift else product >>> shift) &&& 65535

def tcgPmpyShift (signed : Bool) (a b count : BitVec 64) : BitVec 64 :=
  let lane (start : Nat) :=
    cPmpyShiftLane signed count ((a >>> start).extractLsb' 0 16) ((b >>> start).extractLsb' 0 16)
  lane 0 ||| (lane 16 <<< (16 : Nat)) ||| (lane 32 <<< (32 : Nat)) ||| (lane 48 <<< (48 : Nat))

def sdmPmpyShift (signed : Bool) (a b count : BitVec 64) : BitVec 64 :=
  let lane (start : Nat) :=
    (sdmProduct32 signed (a.extractLsb' start 16) (b.extractLsb' start 16)).extractLsb' count.toNat 16
  lane 48 ++ lane 32 ++ lane 16 ++ lane 0

private theorem laneMask (x : BitVec 64) :
    x &&& 65535 = (x.extractLsb' 0 16).zeroExtend 64 := by bv_decide

private theorem pmpyShiftLane_matches (signed : Bool) (count : BitVec 64)
    (x y : BitVec 16) (valid : PmpyShiftCount count) :
    cPmpyShiftLane signed count x y =
      ((sdmProduct32 signed x y).extractLsb' count.toNat 16).zeroExtend 64 := by
  unfold cPmpyShiftLane
  rw [laneMask, shiftProduct _ _ _ valid, productLow32]

private theorem laneAppend (a b c d : BitVec 16) :
    a.zeroExtend 64 ||| (b.zeroExtend 64 <<< (16 : Nat)) |||
      (c.zeroExtend 64 <<< (32 : Nat)) ||| (d.zeroExtend 64 <<< (48 : Nat)) = d ++ c ++ b ++ a := by
  bv_decide

theorem pmpyShift_matches (signed : Bool) (a b count : BitVec 64)
    (valid : PmpyShiftCount count) : tcgPmpyShift signed a b count = sdmPmpyShift signed a b count := by
  unfold tcgPmpyShift sdmPmpyShift
  simp only [pmpyShiftLane_matches _ _ _ _ valid]
  exact laneAppend _ _ _ _

