/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64GenericBookkeeping (GenericIR TcgValue andIR moveIR)

def cWrapWord {Label : Type} [DecidableEq Label] (site : Nat) (subtract : Bool)
    (dst a b : Fin 128) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let left := registerValue a
    let right := registerValue b
    let high : TcgValue Label := .simdTemporary site 0
    let sum : TcgValue Label := .simdTemporary site 1
    let result : TcgValue Label := .simdResult site
    let merge :=
      if subtract then
        andIR high right (~~~0xffffffff#64) ++
          [.subI64 sum left right, .subI64 high left high]
      else
        andIR high left (~~~0xffffffff#64) ++
          [.addI64 sum left right, .addI64 high high right]
    merge ++ [.depositI64 result high sum 0 32] ++ moveIR (.gr dst) result

def wrapWord {Label : Type} (site : Nat) (subtract : Bool) (dst a b : Fin 128) :
    List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let input1 := registerValue a
    let input2 := registerValue b
    let upper : TcgValue Label := .simdTemporary site 0
    let lower : TcgValue Label := .simdTemporary site 1
    let result : TcgValue Label := .simdResult site
    let mask := TcgValue.literal 0xffffffff00000000
    (if subtract then
      [.andI64 upper input2 mask, .subI64 lower input1 input2, .subI64 upper input1 upper]
    else
      [.andI64 upper input1 mask, .addI64 lower input1 input2, .addI64 upper upper input2]) ++
      [.depositI64 result upper lower 0 32, .movI64 (.gr dst) result]

theorem wrapWordDataPublication {Label : Type} [DecidableEq Label] (site : Nat)
    (subtract : Bool) (dst a b : Fin 128) :
    cWrapWord (Label := Label) site subtract dst a b = wrapWord site subtract dst a b := by
  cases subtract <;> simp [cWrapWord, wrapWord, andIR, moveIR]

end IA64Simd.Emission
