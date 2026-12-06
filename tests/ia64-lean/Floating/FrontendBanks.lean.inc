/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpPublication

structure Cache where
  enabled : BitVec 2
  rotatingSynced : Bool

inductive PredicateValue where
  | literal (value : Bool)
  | register (index : Fin 64)
  | saved
  deriving DecidableEq

inductive LocalOp where
  | saveQualifier (value : PredicateValue)
  | clearPredicate (target : Fin 64)
  | clearPredicateIfFalse (target : Fin 64) (qualifier : PredicateValue)
  | branchIfFalse (qualifier : PredicateValue)
  | afterPredicate
  | maskDisabled (mask : BitVec 64)
  | branchEnabled
  | disabledIsrShift (shift : Nat)
  | storeIsr
  | disabledException (code : BitVec 32)
  | enabled
  | loadRotation
  | loadMaterializedRotation
  | branchRotationMatches
  | syncRotation
  | rotationMatches
  deriving DecidableEq

def cBank (reg : BitVec 7) : BitVec 2 :=
  if reg ≥ 32 then 2 else if reg ≥ 2 then 1 else 0

def referenceBank (reg : BitVec 7) : BitVec 2 :=
  (if 2 ≤ reg ∧ reg < 32 then 1 else 0) ||| (if 32 ≤ reg then 2 else 0)

theorem bank_matches (reg : BitVec 7) : cBank reg = referenceBank reg := by
  simp only [cBank, referenceBank, ge_iff_le]
  bv_decide

def selectedBanks (bank : BitVec 7 → BitVec 2) (args : Operands) (selectors : List Selector) :
    BitVec 2 :=
  selectors.foldr (fun s bits => bank ((expectedArg args s).setWidth 7) ||| bits) 0

private def cDisabledOps (sets already : BitVec 2) : List LocalOp :=
  let unchecked := sets &&& ~~~already
  if unchecked = 0 then []
  else
    let mask := (if unchecked &&& 1 ≠ 0 then 1#64 <<< 18#64 else 0) |||
      (if unchecked &&& 2 ≠ 0 then 1#64 <<< 19#64 else 0)
    [.maskDisabled mask, .branchEnabled, .disabledIsrShift 18, .storeIsr,
      .disabledException 31, .enabled]

private def referenceDisabledOps (sets already : BitVec 2) : List LocalOp :=
  let low := sets.getLsbD 0 && !already.getLsbD 0
  let high := sets.getLsbD 1 && !already.getLsbD 1
  if low || high then
    let mask := (if low then 0x40000 else 0) + (if high then 0x80000 else 0)
    [.maskDisabled mask, .branchEnabled, .disabledIsrShift 18, .storeIsr,
      .disabledException 31, .enabled]
  else []

theorem disabled_match (sets already : BitVec 2) :
    cDisabledOps sets already = referenceDisabledOps sets already := by
  have branch : (sets &&& ~~~already) ≠ 0 ↔
      (sets.getLsbD 0 && !already.getLsbD 0 || sets.getLsbD 1 && !already.getLsbD 1) = true := by
    bv_decide
  have mask : (if (sets &&& ~~~already) &&& 1 ≠ 0 then 1#64 <<< 18#64 else 0) |||
      (if (sets &&& ~~~already) &&& 2 ≠ 0 then 1#64 <<< 19#64 else 0) =
      (if sets.getLsbD 0 && !already.getLsbD 0 then 0x40000 else 0) +
      (if sets.getLsbD 1 && !already.getLsbD 1 then 0x80000 else 0) := by
    bv_decide
  by_cases h : (sets &&& ~~~already) = 0
  · have noGuard : ¬(sets.getLsbD 0 && !already.getLsbD 0 ||
        sets.getLsbD 1 && !already.getLsbD 1) = true := fun trigger => (branch.mpr trigger) h
    simp only [cDisabledOps, if_pos h, referenceDisabledOps, if_neg noGuard]
  · simp only [cDisabledOps, if_neg h, mask, referenceDisabledOps, if_pos (branch.mp h)]

private def rotationSequence : List LocalOp :=
  [.loadRotation, .loadMaterializedRotation, .branchRotationMatches, .syncRotation, .rotationMatches]

private def cRotationOps (sets : BitVec 2) (known : Bool) : List LocalOp :=
  if (sets &&& 2) = 0 || known then [] else rotationSequence

private def referenceRotationOps (sets : BitVec 2) (known : Bool) : List LocalOp :=
  if sets.getLsbD 1 && !known then rotationSequence else []

theorem rotation_match (sets : BitVec 2) (known : Bool) :
    cRotationOps sets known = referenceRotationOps sets known := by
  have present : ((sets &&& 2 = 0) || known) = !(sets.getLsbD 1 && !known) := by
    bv_decide
  simp only [cRotationOps, present, referenceRotationOps]
  cases (sets.getLsbD 1 && !known) <;> rfl

def cAdmission (o : Cache) (op : Opcode) (i : Operands) : List LocalOp :=
  let recipe := sourceRecipe op
  let sets := selectedBanks cBank i (recipe.reads ++ recipe.writes)
  cDisabledOps sets o.enabled ++ cRotationOps sets o.rotatingSynced

def expectedAdmission (o : Cache) (op : Opcode) (i : Operands) : List LocalOp :=
  let recipe := referenceRecipe op
  let sets := selectedBanks referenceBank i (recipe.reads ++ recipe.writes)
  referenceDisabledOps sets o.enabled ++ referenceRotationOps sets o.rotatingSynced

theorem admission_matches (o : Cache) (op : Opcode) (i : Operands) :
    cAdmission o op i = expectedAdmission o op i := by
  have bank : cBank = referenceBank := funext bank_matches
  simp only [cAdmission, expectedAdmission, recipes_match, bank, disabled_match, rotation_match]

end IA64FpPublication
