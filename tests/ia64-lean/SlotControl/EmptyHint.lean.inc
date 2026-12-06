/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Hint

open IA64Alu FullDecodeSpec FullDecodeImplementation

inductive Opcode where
  | HINT_I | HINT_B | BRP

def format : Opcode → Form
  | .HINT_I => .iMisc .hint
  | .HINT_B => .branch .hint
  | .BRP => .branch .predict

def decoder : Opcode → Word → Word → Word → BitVec 2 → Observation
  | .HINT_I => bundleHINT_I
  | .HINT_B => bundleHINT_B
  | .BRP => bundleBRP

private theorem decode_complete (op : Opcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) (decoder op) := by
  cases op
  · exact HINT_I_complete
  · exact HINT_B_complete
  · exact BRP_complete

private def cHintIssue (o : AluSlotOptions) (i : IA64Tcg.Slot) : List AluSlotOp :=
  if !(o.recordIIPA || o.trackSuppression) then []
  else match cPredicateGate i.qp o.facts.predicate with
    | .direct | .nullified => []
    | .skipWhen cond qp => [.predicateBranch cond qp, .afterPredicate]

private def expectedHintIssue (o : AluSlotOptions) (i : IA64Tcg.Slot) : List AluSlotOp :=
  if o.recordIIPA = true ∨ o.trackSuppression = true then
    match predicateGateSpec i.qp o.facts.predicate with
    | .skipWhen cond qp => [.predicateBranch cond qp, .afterPredicate]
    | _ => []
  else []

private theorem hintIssue_matches (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    cHintIssue o i = expectedHintIssue o i := by
  cases hrec : o.recordIIPA <;> cases htrack : o.trackSuppression <;>
    cases hgate : predicateGateSpec i.qp o.facts.predicate <;>
    simp [cHintIssue, expectedHintIssue, hrec, htrack, hgate, predicateGate_match]

private def cHintSlot (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    List AluSlotOp :=
  cFeaturePrelude o i ++ cHintIssue o i ++ cFeatureCompletion s o i

private def expectedHintSlot (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    List AluSlotOp :=
  featurePrelude o i ++ expectedHintIssue o i ++ featureCompletion s o i

private theorem hintSlot_matches (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    cHintSlot s o i = expectedHintSlot s o i := by
  rw [cHintSlot, expectedHintSlot, featurePrelude_match, hintIssue_matches, featureCompletion_match]

def cHintBundle (s : IA64Slot.State) (o : AluSlotOptions) (op : Opcode)
    (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let wire := decoder op low high ip index
  if wire.getLsbD 394 then some (cHintSlot s o (emittedRecord wire)) else none

def expectedHintBundle (s : IA64Slot.State) (o : AluSlotOptions) (op : Opcode)
    (low high ip : Word) (index : BitVec 2) : Option (List AluSlotOp) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high ip index
  if wire.getLsbD 394 then some (expectedHintSlot s o (emittedRecord wire)) else none

private theorem hintIssue_supported (t : TailBuilder) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    (publishSlot t o exit site (expectedHintIssue o i)).isSome = true := by
  unfold expectedHintIssue
  split
  · cases fact : o.facts.predicate with
    | none =>
      by_cases zero : i.qp = 0 <;> simp only [predicateGateSpec, fact, zero, if_true, if_false] <;> rfl
    | some known =>
      cases known <;> simp only [predicateGateSpec, fact] <;> rfl
  · rfl

private theorem hintPublishes (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (t : TailBuilder) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    (publishSlot t o exit site (expectedHintSlot s o i)).isSome = true := by
  unfold expectedHintSlot
  apply publish_append
  · apply publish_append
    · exact featurePrelude_supported _ _ _ _ _
    · exact hintIssue_supported _ _ _ _ _
  · exact featureCompletion_supported _ _ _ _ _ _

theorem publication (op : Opcode) (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi)
    (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let actual := (cHintBundle s o op low high ip index).bind (publishSlot (sourceTail host abi) o exit site)
    let expected := (expectedHintBundle s o op low high ip index).bind (publishSlot (expectedTail abi) o exit site)
    actual = expected ∧
      (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high index →
        actual.isSome = true) := by
  have decoder : cHintBundle s o op low high ip index = expectedHintBundle s o op low high ip index := by
    simp only [cHintBundle, expectedHintBundle, (decode_complete op low high ip index).1, hintSlot_matches]
  dsimp only
  rw [decoder, sourceTail_matches]
  refine ⟨rfl, ?_⟩
  intro recognized
  have present := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (format op) low high ip index).mpr recognized
  simp only [expectedHintBundle, present, if_true]
  exact hintPublishes _ _ _ _ _ _

end IA64Hint
