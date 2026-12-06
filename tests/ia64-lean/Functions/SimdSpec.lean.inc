/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- SDM Vol. 3 psad1 subtracts extended unsigned bytes and accumulates
-- the absolute magnitudes of the signed 9-bit differences.
def byteDistance (a b : Byte) : Word :=
  let delta := a.zeroExtend 9 - b.zeroExtend 9
  let magnitude := if delta.getLsbD 8 then -delta else delta
  magnitude.zeroExtend 64

def sad1 (a b : Word) : Word :=
  (List.range 8).foldl (fun total i =>
    total + byteDistance (a.extractLsb' (i * 8) 8) (b.extractLsb' (i * 8) 8)) 0

def firstZero (zeroLanes : List Bool) : Word :=
  BitVec.ofNat 64 ((zeroLanes.findIdx? id).getD zeroLanes.length)

def zeroByteScan (a : Word) (mostSignificantFirst : Bool) : Word :=
  let lanes := (List.range 8).map fun i => decide (a.extractLsb' (i * 8) 8 = 0)
  let input := if mostSignificantFirst then lanes.reverse else lanes
  firstZero input

def zeroHalfwordScan (a : Word) (mostSignificantFirst : Bool) : Word :=
  let lanes := (List.range 4).map fun i => decide (a.extractLsb' (i * 16) 16 = 0)
  let input := if mostSignificantFirst then lanes.reverse else lanes
  firstZero input

def zeroScan (selector : BitVec 32) (a : Word) : Word :=
  if selector = 0 then zeroByteScan a true
  else if selector = 1 then zeroByteScan a false
  else zeroHalfwordScan a (decide (selector = 2))

end FunctionSpec

namespace FunctionSpec

-- SDM Vol. 3 Table 2-41 and the mux1 pseudocode, high output byte first.
-- This helper's reserved selectors use the byte-zero broadcast fallback.
def byteMux (value : Word) (code : Nat) : Word :=
  let x0 := value.extractLsb' 0 8
  let x1 := value.extractLsb' 8 8
  let x2 := value.extractLsb' 16 8
  let x3 := value.extractLsb' 24 8
  let x4 := value.extractLsb' 32 8
  let x5 := value.extractLsb' 40 8
  let x6 := value.extractLsb' 48 8
  let x7 := value.extractLsb' 56 8
  match code with
  | 8 => x7 ++ x3 ++ x5 ++ x1 ++ x6 ++ x2 ++ x4 ++ x0
  | 9 => x7 ++ x3 ++ x6 ++ x2 ++ x5 ++ x1 ++ x4 ++ x0
  | 10 => x7 ++ x5 ++ x3 ++ x1 ++ x6 ++ x4 ++ x2 ++ x0
  | 11 => x0 ++ x1 ++ x2 ++ x3 ++ x4 ++ x5 ++ x6 ++ x7
  | _ => x0 ++ x0 ++ x0 ++ x0 ++ x0 ++ x0 ++ x0 ++ x0

def selectedHalfword (value : Word) (index : BitVec 2) : BitVec 16 :=
  if index.getLsbD 1 then
    if index.getLsbD 0 then value.extractLsb' 48 16 else value.extractLsb' 32 16
  else if index.getLsbD 0 then value.extractLsb' 16 16 else value.extractLsb' 0 16

def halfwordMux (value : Word) (p : BitVec 32) : Word :=
  selectedHalfword value (p.extractLsb' 6 2) ++ selectedHalfword value (p.extractLsb' 4 2) ++
  selectedHalfword value (p.extractLsb' 2 2) ++ selectedHalfword value (p.extractLsb' 0 2)

def packedMux (op : BitVec 32) (value : Word) (p : BitVec 32) : Word :=
  if op = 0 then byteMux value (p.extractLsb' 0 4).toNat else halfwordMux value p

end FunctionSpec

namespace FunctionSpec

def bytesPacked (lane : Nat → BitVec 8) : Word :=
  lane 7 ++ lane 6 ++ lane 5 ++ lane 4 ++ lane 3 ++ lane 2 ++ lane 1 ++ lane 0

def halfwordsPacked (lane : Nat → BitVec 16) : Word :=
  lane 3 ++ lane 2 ++ lane 1 ++ lane 0

def wordsPacked (lane : Nat → BitVec 32) : Word := lane 1 ++ lane 0

-- SDM Vol. 3 pcmp uses a signed comparison for gt and replicates the
-- per-element Boolean result throughout that element.
def compareLane (greater : Bool) (x y : BitVec width) : BitVec width :=
  if (if greater then y.slt x else decide (x = y)) then BitVec.allOnes width else 0

def comparePacked (op : BitVec 32) (a b : Word) : Word :=
  let greater := op.getLsbD 0
  if op < 2 then bytesPacked (fun i =>
    compareLane greater (a.extractLsb' (i * 8) 8) (b.extractLsb' (i * 8) 8))
  else if op < 4 then halfwordsPacked (fun i =>
    compareLane greater (a.extractLsb' (i * 16) 16) (b.extractLsb' (i * 16) 16))
  else wordsPacked (fun i =>
    compareLane greater (a.extractLsb' (i * 32) 32) (b.extractLsb' (i * 32) 32))

-- IA-64 byte min/max is unsigned and halfword min/max is signed.
def byteExtremum (maximum : Bool) (x y : Byte) : Byte :=
  if (if maximum then decide (x ≤ y) else decide (y ≤ x)) then y else x

def halfwordExtremum (maximum : Bool) (x y : BitVec 16) : BitVec 16 :=
  if (if maximum then x.sle y else y.sle x) then y else x

def extremumPacked (op : BitVec 32) (a b : Word) : Word :=
  let maximum := decide (op = 0 ∨ op = 2)
  if op < 2 then bytesPacked (fun i =>
    byteExtremum maximum (a.extractLsb' (i * 8) 8) (b.extractLsb' (i * 8) 8))
  else halfwordsPacked (fun i =>
    halfwordExtremum maximum (a.extractLsb' (i * 16) 16) (b.extractLsb' (i * 16) 16))

end FunctionSpec
