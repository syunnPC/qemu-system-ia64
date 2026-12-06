/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.NormalScalarEffects
open FullDecodeSpec ValueEffects
open IA64GenericTail (Abi ExitOptions)
open I29Effects (Outcome executeChosen valuesOnly selectedIssue slotBefore slotAfter)

abbrev Result := IA64Tcg.Slot → Values → Word
abbrev NaTResult := IA64Tcg.Slot → Values → Bool

def reference (result : Result) (newNat : NaTResult)
    (i : IA64Tcg.Slot) (v : Values) (sof : BitVec 8) : Outcome :=
  if ScalarEffects.qualifier v i then
    if writable i.dst sof then
      .normal (fun r => if r = i.dst then result i v else v (.gr r),
        fun r => if r = i.dst then newNat i v else natBit v r)
    else .fault (visible v) i.ip i.raw (BitVec.ofNat 32 i.ri.val)
  else .normal (visible v)

theorem normalIssueEffect (o : AluSlotOptions) (i : IA64Tcg.Slot) (v : Values)
    (sof : BitVec 8) (result : Result) (newNat : NaTResult)
    (body : List IrValueInsn)
    (law : i.dst ≠ 0 → ∃ next, execute v body = some next ∧
      visible next =
        (fun r => if r = i.dst then result i v else v (.gr r),
         fun r => if r = i.dst then newNat i v else natBit v r))
    (facts : predicateSound i.qp o.facts.predicate (ScalarEffects.qualifier v i))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (ir : List PublishedAluOp)
    (pub : publishSlot (expectedTail abi) o leave site (normalIssueSpec o i body) = some ir) :
    executeChosen v (selectedIssue i o (ScalarEffects.qualifier v i) sof) (valuesOnly ir) =
      some (reference result newNat i v sof) := by
  have admit : selectedIssue i o (ScalarEffects.qualifier v i) sof =
      architecturalAdmission (ScalarEffects.qualifier v i) i.dst sof i.ip i.raw (BitVec.ofNat 32 i.ri.val) :=
    entryMatches _ _ _ _ _ _ _ _ _ _ facts frameCache
  rw [admit]
  by_cases pred : ScalarEffects.qualifier v i = true
  · by_cases access : writable i.dst sof
    · have ops := I29Effects.issuedValues (expectedTail abi) o leave site i
        body (ScalarEffects.qualifier v i) facts pred ir pub
      obtain ⟨next, observed, effect⟩ := law access.1
      simp [architecturalAdmission, pred, access, reference, executeChosen, ops, observed, effect]
    · simp [architecturalAdmission, pred, access, reference, executeChosen]
  · have no : ScalarEffects.qualifier v i = false := Bool.eq_false_iff.mpr pred
    simp [architecturalAdmission, no, reference, executeChosen]

theorem normalSlotEffect (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) (sof : BitVec 8) (result : Result) (newNat : NaTResult) (body : List IrValueInsn)
    (law : i.dst ≠ 0 → ∃ next, execute v body = some next ∧
      visible next =
        (fun r => if r = i.dst then result i v else v (.gr r),
         fun r => if r = i.dst then newNat i v else natBit v r))
    (facts : predicateSound i.qp o.facts.predicate (ScalarEffects.qualifier v i))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (abi : Abi) (leave : ExitOptions) (site : Nat)
    (actual : Option (List PublishedAluOp))
    (published : actual = publishSlot (expectedTail abi) o leave site (slotSpec s o i body none))
    (present : actual.isSome = true) :
    let pub := publishSlot (expectedTail abi) o leave site
    ∃ pre issue post : List PublishedAluOp,
      actual = some (pre ++ issue ++ post) ∧
      pub (slotBefore i o) = some pre ∧
      pub (normalIssueSpec o i body) = some issue ∧
      pub (slotAfter s i o) = some post ∧
      executeChosen v (selectedIssue i o (ScalarEffects.qualifier v i) sof) (valuesOnly issue) =
        some (reference result newNat i v sof) := by
  dsimp only
  let pub := publishSlot (expectedTail abi) o leave site
  have factored : pub (slotSpec s o i body none) = do
      let pre ← pub (slotBefore i o)
      let issue ← pub (normalIssueSpec o i body)
      let post ← pub (slotAfter s i o)
      return pre ++ issue ++ post := by
    unfold pub
    rw [I29Effects.sharedSlot, List.append_assoc, I29Effects.publish_append_eq, I29Effects.publish_append_eq]
    simp only [Option.bind_assoc, List.append_assoc]
    cases publishSlot (expectedTail abi) o leave site (slotBefore i o) <;>
      cases publishSlot (expectedTail abi) o leave site (normalIssueSpec o i body) <;>
      cases publishSlot (expectedTail abi) o leave site (slotAfter s i o) <;> rfl
  rw [published] at present
  change (pub (slotSpec s o i body none)).isSome = true at present
  rw [factored] at present
  cases first : pub (slotBefore i o)
  · simp [first, Option.bind] at present
  · rename_i pre
    cases middle : pub (normalIssueSpec o i body)
    · simp [first, middle, Option.bind] at present
    · rename_i issue
      cases last : pub (slotAfter s i o)
      · simp [first, middle, last, Option.bind] at present
      · rename_i post
        refine ⟨pre, issue, post, ?_, first, middle, last, ?_⟩
        · rw [published]
          change pub (slotSpec s o i body none) = _
          rw [factored, first, middle, last]
          rfl
        · exact normalIssueEffect o i v sof result newNat body law facts frameCache abi leave site issue middle

end IA64Alu.NormalScalarEffects
