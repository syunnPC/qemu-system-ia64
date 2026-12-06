/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpPublication

open IA64Alu FullDecodeSpec FullDecodeImplementation

def decodeOperands (wire : Observation) : Operands :=
  ⟨wire.extractLsb' 210 7, wire.extractLsb' 202 7, wire.extractLsb' 194 7, wire.extractLsb' 186 7, wire.extractLsb' 178 6,
    wire.extractLsb' 154 2, wire.extractLsb' 146 8, wire.extractLsb' 82 64⟩

inductive Step where
  | common (op : AluSlotOp)
  | fp (op : LocalOp)
  | helper (ops : List IA64GenericTail.Operation)

structure PredicateControl where
  unc : Bool
  clearP2 : Bool

private def flags (wire : Observation) : PredicateControl :=
  ⟨wire.getLsbD 12, wire.getLsbD 11⟩

private def predicateState (i : IA64Tcg.Slot) (cached : Option Bool) : Option Bool :=
  if i.qp = 0 then some true else cached

private def originalQualifier (qp : Fin 64) : Option Bool → PredicateValue
  | some result => .literal result
  | none => .register qp

private def cCopy (i : IA64Tcg.Slot) (p2 : Fin 64) (known : Option Bool) (c : PredicateControl) :
    List LocalOp × PredicateValue :=
  let value := originalQualifier i.qp known
  if (c.unc || (c.clearP2 && i.qp == p2)) && i.qp != 0 then
    ([.saveQualifier value], .saved)
  else ([], value)

private def expectedCopy (i : IA64Tcg.Slot) (p2 : Fin 64) (known : Option Bool) (c : PredicateControl) :
    List LocalOp × PredicateValue :=
  let value := originalQualifier i.qp known
  if i.qp ≠ 0 ∧ (c.unc = true ∨ (c.clearP2 = true ∧ i.qp = p2)) then
    ([.saveQualifier value], .saved)
  else ([], value)

private theorem copy_matches (i : IA64Tcg.Slot) (p2 : Fin 64) (known : Option Bool) (c : PredicateControl) :
    cCopy i p2 known c = expectedCopy i p2 known c := by
  have guard :
      ((c.unc || (c.clearP2 && i.qp == p2)) && i.qp != 0) = true ↔
        i.qp ≠ 0 ∧ (c.unc = true ∨ (c.clearP2 = true ∧ i.qp = p2)) := by
    simp [Bool.and_eq_true, Bool.or_eq_true, beq_iff_eq, and_comm, and_left_comm]
  simp only [cCopy, expectedCopy, guard]

private def cClear (known : Option Bool) (target : Fin 64) (ref : PredicateValue) : List LocalOp :=
  if target != 0 then
    if known = some false then [.clearPredicate target]
    else if known.isNone then [.clearPredicateIfFalse target ref]
    else []
  else []

private def expectedClear (known : Option Bool) (target : Fin 64) (ref : PredicateValue) : List LocalOp :=
  if target = 0 then [] else match known with
    | some false => [.clearPredicate target]
    | none => [.clearPredicateIfFalse target ref]
    | some true => []

private theorem clear_matches (known : Option Bool) (target : Fin 64) (ref : PredicateValue) :
    cClear known target ref = expectedClear known target ref := by
  by_cases zero : target = 0
  · simp [cClear, expectedClear, zero]
  · cases known <;> simp [cClear, expectedClear, zero]
    rename_i value
    cases value <;> rfl

private def cSelected (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (op : Opcode) (common : IA64Tcg.Slot) (i : Operands) (ctl : PredicateControl) : List Step :=
  let recipe := sourceRecipe op
  let pre := (cFeaturePrelude o common).map Step.common
  let performed := (cFeatureCompletion s o common).map Step.common
  let known := predicateState common o.facts.predicate
  let p1 := (i.third.setWidth 6).toFin
  let p2 := i.secondPredicate.toFin
  let equalTargets := recipe.predicatePair && p1 == p2
  let (saved, qp) := cCopy common p2 known ctl
  let fault := (featureFault common 2).map Step.common
  if ctl.unc && equalTargets then pre ++ saved.map Step.fp ++ fault
  else
    let resetPair := if ctl.unc then cClear known p1 qp ++ cClear known p2 qp else []
    let resetP2 := if ctl.clearP2 then cClear known p2 qp else []
    let before := pre ++ (saved ++ resetPair ++ resetP2).map Step.fp
    let invalid := (recipe.fixedDestination && (i.destination ≤ 1)) || equalTargets
    let body := if invalid then fault else (cAdmission f op i).map Step.fp ++ [.helper (cCall host abi site i op)]
    before ++
      match cPredicateGate common.qp known with
      | .nullified => performed
      | .direct => if invalid then body else body ++ performed
      | .skipWhen _ _ => [.fp (.branchIfFalse qp)] ++ body ++ [.fp .afterPredicate] ++ performed

private def expectedSelected (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (abi : IA64GenericTail.Abi) (site : Nat)
    (op : Opcode) (common : IA64Tcg.Slot) (i : Operands) (ctl : PredicateControl) : List Step :=
  let recipe := referenceRecipe op
  let pre := (featurePrelude o common).map Step.common
  let finish := (featureCompletion s o common).map Step.common
  let known := predicateState common o.facts.predicate
  let p1 := (i.third.setWidth 6).toFin
  let p2 := i.secondPredicate.toFin
  let samePair := recipe.predicatePair = true ∧ p1 = p2
  let (remembered, qual) := expectedCopy common p2 known ctl
  let head := pre ++ remembered.map Step.fp
  let fail := (featureFault common 2).map Step.common
  if ctl.unc = true ∧ samePair then head ++ fail
  else
    let preclear := (if ctl.unc then expectedClear known p1 qual ++ expectedClear known p2 qual else []) ++
      (if ctl.clearP2 then expectedClear known p2 qual else [])
    let invalid := (recipe.fixedDestination = true ∧ (i.destination = 0 ∨ i.destination = 1)) ∨ samePair
    let body := if invalid then fail else (expectedAdmission f op i).map Step.fp ++
      [.helper (expectedCall abi site i op)]
    head ++ preclear.map Step.fp ++
      match predicateGateSpec common.qp known with
      | .nullified => finish
      | .direct => body ++ (if invalid then [] else finish)
      | .skipWhen _ _ => .fp (.branchIfFalse qual) :: (body ++ [.fp .afterPredicate] ++ finish)

private theorem faultLeavesNoTail (invalid : Prop) [Decidable invalid] (body tail : List Step) :
    (if invalid then body else body ++ tail) = body ++ (if invalid then [] else tail) := by
  by_cases h : invalid <;> simp [h]

theorem slot_matches (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (op : Opcode) (common : IA64Tcg.Slot) (i : Operands) (ctl : PredicateControl) :
    cSelected s o f host abi site op common i ctl = expectedSelected s o f abi site op common i ctl := by
  have fixed : i.destination ≤ 1 ↔ (i.destination = 0 ∨ i.destination = 1) := by
    generalize i.destination = reg
    bv_decide
  simp only [cSelected, expectedSelected, recipes_match, featurePrelude_match, featureCompletion_match,
    copy_matches, clear_matches, predicateGate_match, admission_matches, call_matches,
    Bool.and_eq_true, Bool.or_eq_true, beq_iff_eq, fixed, decide_eq_true_eq, List.map_append,
    List.append_assoc, List.cons_append, List.singleton_append, List.nil_append]
  split
  · rfl
  · cases route : predicateGateSpec common.qp (predicateState common o.facts.predicate)
    · rfl
    · rw [faultLeavesNoTail]
    · rfl

def cBundleSteps (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2) : Option (List Step) :=
  let wire := decoder op low high ip index
  if wire.getLsbD 394 then
    some (cSelected s o f host abi site op (emittedRecord wire) (decodeOperands wire) (flags wire))
  else none

def expectedBundleSteps (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (abi : IA64GenericTail.Abi) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2) : Option (List Step) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm op) low high ip index
  if wire.getLsbD 394 then
    some (expectedSelected s o f abi site op (emittedRecord wire) (decodeOperands wire) (flags wire))
  else none

theorem bundleSteps_match (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2) :
    cBundleSteps s o f host abi site op low high ip index = expectedBundleSteps s o f abi site op low high ip index ∧
    (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm op) low high index →
      (cBundleSteps s o f host abi site op low high ip index).isSome = true) := by
  have same : cBundleSteps s o f host abi site op low high ip index =
      expectedBundleSteps s o f abi site op low high ip index := by
    simp only [cBundleSteps, expectedBundleSteps, (decoder_matches op low high ip index).1, slot_matches]
  refine ⟨same, ?_⟩
  intro encoded
  have present := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (encodingForm op) low high ip index).mpr encoded
  simp only [same, expectedBundleSteps, present, if_true, Option.isSome_some]

end IA64FpPublication
