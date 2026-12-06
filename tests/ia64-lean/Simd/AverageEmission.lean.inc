/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64GenericTail (Word)
open IA64GenericBookkeeping (GenericIR TcgValue andIR moveIR plainAndMask andIR_plain)

def registerValue {Label : Type} (reg : Fin 128) : TcgValue Label :=
  if reg.val = 0 then .literal 0 else .gr reg

def cRepeatedLowBit (halfword : Bool) : Word :=
  let bits := if halfword then 16 else 8
  (List.range (64 / bits)).foldl (fun word i => word ||| (1#64 <<< BitVec.ofNat 64 (i * bits))) 0

def repeatedLowBit (halfword : Bool) : Word :=
  if halfword then 0x0001000100010001 else 0x0101010101010101

theorem repeatedLowBitPublication (halfword : Bool) :
    cRepeatedLowBit halfword = repeatedLowBit halfword := by
  cases halfword <;> decide

def cAverage {Label : Type} [DecidableEq Label] (site : Nat)
    (halfword : Bool) (dst a b : Fin 128) (imm : Word) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let left := registerValue a
    let right := registerValue b
    let different : TcgValue Label := .simdTemporary site 0
    let half : TcgValue Label := .simdTemporary site 1
    let result : TcgValue Label := .simdResult site
    let mask := cRepeatedLowBit halfword
    let sel := if imm = 0 then (if halfword then 1 else 0) else (if halfword then 5 else 4)
    let setup := [.xorI64 different left right] ++
      andIR half different (~~~mask) ++ [.shrI64 half half 1]
    let round := if sel ≥ (4 : Nat) then
      [.orI64 result left right, .subI64 result result half]
      else [.andI64 result left right, .addI64 result result half] ++
        andIR different different mask ++ [.orI64 result result different]
    setup ++ round ++ moveIR (.gr dst) result

def average {Label : Type} (site : Nat) (halfword : Bool) (dst a b : Fin 128)
    (imm : Word) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let left := registerValue a
    let right := registerValue b
    let diff : TcgValue Label := .simdTemporary site 0
    let half : TcgValue Label := .simdTemporary site 1
    let result : TcgValue Label := .simdResult site
    let mask := repeatedLowBit halfword
    let setup := [.xorI64 diff left right, .andI64 half diff (.literal (~~~mask)), .shrI64 half half 1]
    let round := if imm = 0 then
      [.andI64 result left right, .addI64 result result half,
       .andI64 diff diff (.literal mask), .orI64 result result diff]
      else [.orI64 result left right, .subI64 result result half]
    setup ++ round ++ [.movI64 (.gr dst) result]

theorem averageEmission {Label : Type} [DecidableEq Label] (site : Nat)
    (halfword : Bool) (dst a b : Fin 128) (imm : Word) :
    cAverage (Label := Label) site halfword dst a b imm = average site halfword dst a b imm := by
  have full (lanes : Bool) : plainAndMask (~~~(repeatedLowBit lanes)) := by
    cases lanes <;> unfold plainAndMask <;> decide
  have low (lanes : Bool) : plainAndMask (repeatedLowBit lanes) := by
    cases lanes <;> unfold plainAndMask <;> decide
  simp only [cAverage, average, repeatedLowBitPublication, andIR_plain _ _ _ (full halfword),
    andIR_plain _ _ _ (low halfword)]
  cases halfword <;> by_cases q : imm = 0#64 <;> simp [q, moveIR]

end IA64Simd.Emission
