/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

inductive NaTInputs where
  | right
  | both
  deriving DecidableEq

def fastNaTKindSpec : Opcode → Option NaTInputs
  | .ADDS | .ADDL | .AND_IMM | .OR_IMM | .XOR_IMM => some .right
  | .ADD | .SUB | .AND | .OR | .XOR => some .both
  | _ => none

-- The two reads are arguments of the same C call. Their evaluation order
-- may vary, but the resolved operand positions of the OR are fixed.
inductive ReadEvaluation where
  | leftFirst
  | rightFirst
  deriving DecidableEq

private def fastKnown (kind : NaTInputs) (left right : PackedNaTFact) : PackedNaTFact :=
  match kind, left, right with
  | .right, _, fact => fact
  | .both, .set, _ | .both, _, .set => .set
  | .both, .clear, .clear => .clear
  | .both, _, _ => .unknown

private def newBitSpec (kind : NaTInputs) (new : PackedNaTFact)
    (l r : AluGR) (order : ReadEvaluation) : List PackedNaTOp × PackedNaTArg :=
  match new with
  | .clear => ([], .constant 0)
  | .set => ([], .constant 1)
  | .unknown =>
    match kind, order with
    | .right, _ => packedReadSpec r 1
    | .both, .leftFirst =>
      let (earlier, first) := packedReadSpec l 2
      let (later, second) := packedReadSpec r (2 + earlier.length / 2)
      let combined := PackedNaTArg.temp 1
      (earlier ++ later ++ [.or combined first second], combined)
    | .both, .rightFirst =>
      let (earlier, second) := packedReadSpec r 2
      let (later, first) := packedReadSpec l (2 + earlier.length / 2)
      let combined := PackedNaTArg.temp 1
      (earlier ++ later ++ [.or combined first second], combined)

def fastPackedNatSpec (kind : NaTInputs) (dst l r : AluGR) (qp : IA64Tcg.Predicate)
    (clear set : Nat → BitVec 64) (order : ReadEvaluation) : List PackedNaTOp :=
  let facts := packedNaTFactSpec clear set
  let result := fastKnown kind (facts l) (facts r)
  if result = facts dst ∧ result ≠ .unknown then []
  else
    let (ops, source) := newBitSpec kind result l r order
    ops ++ [.deposit (.temp 0) (.word 0) source dst.val, .conditionalWrite qp (.temp 0)]

end IA64Alu
