/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpPublication

open IA64GenericTail

inductive Selector where
  | destination | first | second | third | secondPredicate | status | unsignedMode | truncate | immediate
  | literal (value : Nat)
  deriving DecidableEq

structure Operands where
  destination : BitVec 7
  first : BitVec 7
  second : BitVec 7
  third : BitVec 7
  secondPredicate : BitVec 6
  status : BitVec 2
  precision : BitVec 8
  immediate : BitVec 64

def cArg (i : Operands) : Selector → BitVec 32
  | .destination => i.destination.zeroExtend 32
  | .first => i.first.zeroExtend 32
  | .second => i.second.zeroExtend 32
  | .third => i.third.zeroExtend 32
  | .secondPredicate => i.secondPredicate.zeroExtend 32
  | .status => (i.status.zeroExtend 32 &&& 3#32) ||| (i.precision.zeroExtend 32 <<< 2#32)
  | .unsignedMode => (i.immediate &&& 1#64).setWidth 32
  | .truncate => ((i.immediate >>> 1#64) &&& 1#64).setWidth 32
  | .immediate => i.immediate.setWidth 32
  | .literal value => BitVec.ofNat 32 value

def expectedArg (i : Operands) : Selector → BitVec 32
  | .destination => i.destination.zeroExtend 32
  | .first => i.first.zeroExtend 32
  | .second => i.second.zeroExtend 32
  | .third => i.third.zeroExtend 32
  | .secondPredicate => i.secondPredicate.zeroExtend 32
  | .status => (i.precision ++ i.status).zeroExtend 32
  | .unsignedMode => (i.immediate.extractLsb' 0 1).zeroExtend 32
  | .truncate => (i.immediate.extractLsb' 1 1).zeroExtend 32
  | .immediate => i.immediate.extractLsb' 0 32
  | .literal value => BitVec.ofNat 32 value

theorem arguments_match (i : Operands) (s : Selector) : cArg i s = expectedArg i s := by
  cases s <;> simp only [cArg, expectedArg]
  · generalize i.status = sf
    generalize i.precision = p
    bv_decide
  all_goals generalize i.immediate = imm; bv_decide

end IA64FpPublication
