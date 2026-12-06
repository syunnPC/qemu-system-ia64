/- SPDX-License-Identifier: GPL-2.0-or-later -/

def cSimdLane (a : Word) (index bits : BitVec 32) : Word :=
  (a >>> (index * bits).zeroExtend 64) &&& (((1 : Word) <<< bits.zeroExtend 64) - 1)

def cSadTerm (a b : Word) (lane : Nat) : Word :=
  let left := cSimdLane a (BitVec.ofNat 32 lane) 8
  let right := cSimdLane b (BitVec.ofNat 32 lane) 8
  if right < left then left - right else right - left

def cSad1 (a b : Word) : Word :=
  (List.range 8).foldl (fun total i => total + cSadTerm a b i) 0

def cFirstAt (rank : Nat) : List Bool → Nat
  | [] => rank
  | next :: remaining => if next then rank else cFirstAt (rank + 1) remaining

def cZeroScanLaneOrder (bits n : Nat) (a : Word) (descending : Bool) : Word :=
  let ranks := List.range n
  let order := if descending then ranks.map (fun rank => n - 1 - rank) else ranks
  let zeroLanes := order.map fun i =>
    decide (cSimdLane a (BitVec.ofNat 32 i) (BitVec.ofNat 32 bits) = 0)
  BitVec.ofNat 64 (cFirstAt 0 zeroLanes)

def cZeroScan (selector : BitVec 32) (a : Word) : Word :=
  let bits := if selector ≤ 1 then 8 else 16
  let count := 64 / bits
  cZeroScanLaneOrder bits count a (decide (selector = 0 ∨ selector = 2))

def cHelper_simd_psad1 := cSad1
def cHelper_simd_czx := cZeroScan

def cMuxTable : Array (Array (BitVec 32)) := @MUX_TABLE@

def cByteMux (value : Word) (code : Nat) : Word :=
  let permutation := cMuxTable[code]!
  (List.range 8).foldl (fun result i =>
    result ||| (cSimdLane value permutation[i]! 8 <<< BitVec.ofNat 64 (i * 8))) 0

def cHalfwordMux (value : Word) (imm : BitVec 32) : Word :=
  (List.range 4).foldl (fun result i =>
    let lane := (imm >>> BitVec.ofNat 32 (i * 2)) &&& 3
    result ||| (cSimdLane value lane 16 <<< BitVec.ofNat 64 (i * 16))) 0

def cMux (op : BitVec 32) (value : Word) (p : BitVec 32) : Word :=
  if op = 0 then cByteMux value (p &&& 15).toNat else cHalfwordMux value p

def cHelper_simd_mux := cMux

def cSignedSimdLane (a : Word) (i bits : Nat) : Word :=
  ((cSimdLane a (BitVec.ofNat 32 i) (BitVec.ofNat 32 bits)) <<<
    (BitVec.ofNat 64 (64 - bits))).sshiftRight (64 - bits)

def cPackLanes (bits : Nat) (lane : Nat → Word) : Word :=
  (List.range (64 / bits)).foldl (fun result i =>
    result ||| (lane i <<< BitVec.ofNat 64 (i * bits))) 0

def cCmpLanes (bits : Nat) (gt : Bool) (a b : Word) : Word :=
  let mask := ((1 : Word) <<< BitVec.ofNat 64 bits) - 1
  cPackLanes bits fun i =>
    let yes := if gt then (cSignedSimdLane b i bits).slt (cSignedSimdLane a i bits)
      else decide (cSimdLane a (BitVec.ofNat 32 i) (BitVec.ofNat 32 bits) =
                   cSimdLane b (BitVec.ofNat 32 i) (BitVec.ofNat 32 bits))
    if yes then mask else 0

def cPcmp (op : BitVec 32) (a b : Word) : Word :=
  let bits := if op = 0 ∨ op = 1 then 8 else if op = 2 ∨ op = 3 then 16 else 32
  let gt := decide (op &&& 1 ≠ 0)
  cCmpLanes bits gt a b

def cExtremeLanes (bits : Nat) (maximum : Bool) (a b : Word) : Word :=
  cPackLanes bits fun i =>
    let left := cSimdLane a (BitVec.ofNat 32 i) (BitVec.ofNat 32 bits)
    let right := cSimdLane b (BitVec.ofNat 32 i) (BitVec.ofNat 32 bits)
    if bits = 16 then
      let sl := cSignedSimdLane a i bits
      let sr := cSignedSimdLane b i bits
      if maximum then (if sr.slt sl then left else right)
      else if sl.slt sr then left else right
    else if maximum then (if right < left then left else right)
    else if left < right then left else right

def cPminmax (op : BitVec 32) (a b : Word) : Word :=
  let bits := if op ≤ 1 then 8 else 16
  cExtremeLanes bits (decide (op = 0 ∨ op = 2)) a b

def cHelper_simd_pcmp := cPcmp

def cHelper_simd_pminmax := cPminmax
