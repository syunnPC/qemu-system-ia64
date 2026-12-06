/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

inductive PackedNaTFact where
  | clear | set | unknown
  deriving DecidableEq

inductive PackedNaTArg where
  | word (index : Nat)
  | temp (index : Nat)
  | constant (value : BitVec 64)
  deriving DecidableEq

inductive PackedNaTOp where
  | dirty (operation : DirtyOp)
  | andi (output input : PackedNaTArg) (mask : BitVec 64)
  | ori (output input : PackedNaTArg) (mask : BitVec 64)
  | shri (output input : PackedNaTArg) (shift : Nat)
  | or (output first second : PackedNaTArg)
  | testSelect (output test : PackedNaTArg) (mask : BitVec 64) (nonzero zero : PackedNaTArg)
  | deposit (output base bit : PackedNaTArg) (position : Nat)
  | conditionalWrite (qp : IA64Tcg.Predicate) (source : PackedNaTArg)
  deriving DecidableEq

abbrev AluGR := IA64Tcg.Reg
abbrev DirtyFacts := Option (Nat → BitVec 64)

private def bank (r : AluGR) : PackedNaTArg := .word (r.val / 64)
private def position (r : AluGR) : Nat := r.val % 64
private def bit (r : AluGR) : BitVec 64 := (1 : BitVec 64) <<< position r

def packedNaTFactSpec (clear set : Nat → BitVec 64) (r : AluGR) : PackedNaTFact :=
  if r = 0 ∨ (clear (r.val / 64)).getLsbD (position r) then .clear
  else if (set (r.val / 64)).getLsbD (position r) then .set
  else .unknown

private def dirtySpec (dirty : DirtyFacts) (r : AluGR) : List PackedNaTOp :=
  (dirtyOpsSpec r dirty).map .dirty

def packedClearSetSpec (write : Bool) (old : PackedNaTFact) (r : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = 0 then [] else
    let update := if write then
      if old = .set then [] else [PackedNaTOp.ori (bank r) (bank r) (bit r)]
    else
      if old = .clear then [] else [PackedNaTOp.andi (bank r) (bank r) (~~~bit r)]
    dirtySpec dirty r ++ update

def packedMaskedSpec (old : PackedNaTFact) (r : AluGR) (dirty : DirtyFacts)
    (test : PackedNaTArg) (mask : BitVec 64) (fresh : Nat) : List PackedNaTOp :=
  if r = 0 then [] else
    let dst := bank r
    let zero := if old = .clear then dst else PackedNaTArg.temp fresh
    let next := if old = .clear then fresh else fresh + 1
    let one := if old = .set then dst else PackedNaTArg.temp next
    dirtySpec dirty r ++
    (if old = .clear then [] else [.andi zero dst (~~~bit r)]) ++
    (if old = .set then [] else [.ori one dst (bit r)]) ++
    [.testSelect dst test mask one zero]

def packedReadSpec (r : AluGR) (fresh : Nat) : List PackedNaTOp × PackedNaTArg :=
  if r = 0 then ([], .constant 0)
  else
    let result := PackedNaTArg.temp fresh
    ([.shri result (bank r) (position r), .andi result result 1], result)

private def packedUnary (facts : AluGR → PackedNaTFact) (r s : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = 0 then []
  else if r = s then dirtySpec dirty r
  else match facts s with
    | .clear => packedClearSetSpec false (facts r) r dirty
    | .set => packedClearSetSpec true (facts r) r dirty
    | .unknown => packedMaskedSpec (facts r) r dirty (bank s) (bit s) 0

private def packedMerge (facts : AluGR → PackedNaTFact) (r s : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = 0 then []
  else if r = s ∨ facts r = .set then dirtySpec dirty r
  else match facts s with
    | .clear => dirtySpec dirty r
    | .set => packedClearSetSpec true (facts r) r dirty
    | .unknown =>
      let selected := PackedNaTArg.temp 0
      dirtySpec dirty r ++
        [.ori selected (bank r) (bit r), .testSelect (bank r) (bank s) (bit s) selected (bank r)]

private def packedDistinctBanks (old : PackedNaTFact) (r s t : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  let (left, value) := packedReadSpec s 0
  let (right, other) := packedReadSpec t (left.length / 2)
  left ++ right ++ [.or value value other] ++
    packedMaskedSpec old r dirty value 1 ((left.length + right.length) / 2)

private def packedBinary (facts : AluGR → PackedNaTFact) (r s t : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = 0 then [] else match facts s, facts t with
    | .set, _ | _, .set => packedClearSetSpec true (facts r) r dirty
    | .clear, _ => packedUnary facts r t dirty
    | _, .clear => packedUnary facts r s dirty
    | .unknown, .unknown =>
      if bank s = bank t then packedMaskedSpec (facts r) r dirty (bank s) (bit s ||| bit t) 0
      else packedDistinctBanks (facts r) r s t dirty

def ordinaryPackedNaTSpec (transfer : NatTransfer) (dst left right : AluGR)
    (clear set : Nat → BitVec 64) (dirty : DirtyFacts) : List PackedNaTOp :=
  let facts := packedNaTFactSpec clear set
  let input : NatSource → AluGR
    | .left => left
    | .right => right
  match transfer with
  | .unary _ source => packedUnary facts dst (input source) dirty
  | .binary .base l r => packedBinary facts dst (input l) (input r) dirty
  | .binary .optimized l r =>
    let s := input l
    let t := input r
    if dst = 0 then []
    else if s = t then packedUnary facts dst s dirty
    else if dst = s then packedMerge facts dst t dirty
    else if dst = t then packedMerge facts dst s dirty
    else packedBinary facts dst s t dirty

end IA64Alu
