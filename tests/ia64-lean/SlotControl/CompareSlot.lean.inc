/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Compare

open IA64Alu

structure SlotInput where
  common : IA64Tcg.Slot
  data : Operands
  unc : Bool

abbrev SlotOp := Sum AluSlotOp Operation

private def originalQualifier (qp : Predicate) : Option Bool → ValueArgument
  | some true => .constant 1
  | some false => .constant 0
  | none => .pr qp

private def copiedQualifier (i : SlotInput) (known : Option Bool) :
    List Operation × ValueArgument :=
  let base := originalQualifier i.common.qp known
  if i.unc && i.common.qp != 0 then
    ([move (.temporary 4) base], .temporary 4)
  else ([], base)

private def clearWhenFalse (target : Predicate) (source : ValueArgument) : List Operation :=
  guarded target [.value ⟨.movcond .eq,
    [.pr target, source, .constant 0, .constant 0, .pr target]⟩]

private def uncWrites (i : SlotInput) (known : Option Bool) (source : ValueArgument) :
    List Operation :=
  if i.unc then
    match known with
    | some true => []
    | some false => clears i.data.firstPredicate i.data.secondPredicate
    | none => clearWhenFalse i.data.firstPredicate source ++ clearWhenFalse i.data.secondPredicate source
  else []

private def rememberedQualifier (i : SlotInput) (known : Option Bool) :
    List Operation × ValueArgument :=
  let source := match known with
    | none => ValueArgument.pr i.common.qp
    | some value => .constant (if value then 1 else 0)
  match i.unc with
  | false => ([], source)
  | true =>
    if i.common.qp = 0 then ([], source)
    else ([move (.temporary 4) source], .temporary 4)

private def precomparisonWrites (i : SlotInput) (known : Option Bool)
    (qualifier : ValueArgument) : List Operation :=
  let p := i.data.firstPredicate
  let q := i.data.secondPredicate
  match i.unc, known with
  | true, some false => targetMov p (.constant 0) ++ targetMov q (.constant 0)
  | true, none => clearWhenFalse p qualifier ++ clearWhenFalse q qualifier
  | _, _ => []

private theorem copiedQualifier_matches (i : SlotInput) (known : Option Bool) :
    copiedQualifier i known = rememberedQualifier i known := by
  cases unc : i.unc <;> cases known <;>
    by_cases p0 : i.common.qp = 0 <;> simp [copiedQualifier, rememberedQualifier, originalQualifier, unc, p0]
  all_goals rename_i truth; cases truth <;> rfl

private theorem uncWrites_matches (i : SlotInput) (known : Option Bool) (qualifier : ValueArgument) :
    uncWrites i known qualifier = precomparisonWrites i known qualifier := by
  cases unc : i.unc <;> cases known <;> simp [uncWrites, precomparisonWrites, unc, clears]
  all_goals rename_i truth; cases truth <;> rfl

private def control (items : List AluSlotOp) : List SlotOp :=
  items.map .inl

private def data (items : List Operation) : List SlotOp :=
  items.map .inr

private def conditionalIssue (qualifier : ValueArgument) (body tail : List SlotOp) : List SlotOp :=
  [.inr (.branch false qualifier .qualifier)] ++ body ++ [.inr (.label .qualifier)] ++ tail

def cPredicateSlot (s : IA64Slot.State) (o : AluSlotOptions)
    (i : SlotInput) (payload : List Operation) : List SlotOp :=
  let begin := control (cFeaturePrelude o i.common)
  let endOps := control (cFeatureCompletion s o i.common)
  let known := o.facts.predicate
  let (copy, read) := copiedQualifier i known
  let targetsEqual := i.data.firstPredicate == i.data.secondPredicate
  let fault := control (featureFault i.common 2)
  if i.unc && targetsEqual then begin ++ data copy ++ fault
  else
    let first := begin ++ data (copy ++ uncWrites i known read)
    let body := if targetsEqual then fault else data payload
    first ++
      match cPredicateGate i.common.qp known with
      | .nullified => endOps
      | .direct => if targetsEqual then fault else body ++ endOps
      | .skipWhen _ _ => conditionalIssue read body endOps

def expectedPredicateSlot (s : IA64Slot.State) (o : AluSlotOptions)
    (i : SlotInput) (payload : List Operation) : List SlotOp :=
  let (copy, read) := rememberedQualifier i o.facts.predicate
  let pre := control (featurePrelude o i.common) ++ data copy
  let finish := control (featureCompletion s o i.common)
  let failed := control (featureFault i.common 2)
  let body := data payload
  if i.unc ∧ i.data.firstPredicate = i.data.secondPredicate then pre ++ failed
  else
    let early := data (precomparisonWrites i o.facts.predicate read)
    pre ++ early ++
      match predicateGateSpec i.common.qp o.facts.predicate with
      | .nullified => finish
      | .direct =>
        if i.data.firstPredicate = i.data.secondPredicate then failed else body ++ finish
      | .skipWhen _ _ =>
        let issue := if i.data.firstPredicate = i.data.secondPredicate then failed else body
        [.inr (.branch false read .qualifier)] ++ issue ++ [.inr (.label .qualifier)] ++ finish

theorem predicateSlot_matches (s : IA64Slot.State) (o : AluSlotOptions)
    (i : SlotInput) (payload : List Operation) :
    cPredicateSlot s o i payload = expectedPredicateSlot s o i payload := by
  simp only [cPredicateSlot, expectedPredicateSlot, featurePrelude_match, featureCompletion_match,
    predicateGate_match, copiedQualifier_matches, uncWrites_matches,
    Bool.and_eq_true, beq_iff_eq, data, List.map_append,
    List.append_assoc, conditionalIssue]
  by_cases h : i.data.firstPredicate = i.data.secondPredicate <;> simp [h]

def cCompareSlot (s : IA64Slot.State) (o : AluSlotOptions) (ctx : Context)
    (tag : Opcode) (i : SlotInput) : List SlotOp :=
  cPredicateSlot s o i (cCompareBody ctx tag i.data)

def expectedCompareSlot (s : IA64Slot.State) (o : AluSlotOptions) (ctx : Context)
    (tag : Opcode) (i : SlotInput) : List SlotOp :=
  expectedPredicateSlot s o i (expectedCompareBody ctx tag i.data)

theorem compareSlot_matches (s : IA64Slot.State) (o : AluSlotOptions) (ctx : Context)
    (tag : Opcode) (i : SlotInput) :
    cCompareSlot s o ctx tag i = expectedCompareSlot s o ctx tag i := by
  rw [cCompareSlot, expectedCompareSlot, compareBody_matches, predicateSlot_matches]

end IA64Compare
