/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.ScalarEffects

open ValueEffects FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open I29Effects (Outcome executeChosen valuesOnly selectedIssue slotBefore slotAfter)

def qualifier (v : Values) (i : IA64Tcg.Slot) : Bool :=
  decide (v (.pr i.qp) ≠ 0#64)

structure Semantics where
  opcode : Opcode
  result : IA64Tcg.Slot → Values → Word
  resultNaT : IA64Tcg.Slot → Values → Bool

def ordinaryValueOps (tag : Opcode) (o : AluSlotOptions) (i : IA64Tcg.Slot) : List IrValueInsn :=
  (ordinaryValueSpec tag).flatMap (irValueSpec o.valueCaps ∘ bindValueOp i)

def reference (sem : Semantics) (i : IA64Tcg.Slot) (v : Values) (sof : BitVec 8) : Outcome :=
  if qualifier v i then
    if writable i.dst sof then
      .normal (fun r => if r = i.dst then sem.result i v else v (.gr r),
        fun r => if r = i.dst then sem.resultNaT i v else natBit v r)
    else .fault (visible v) i.ip i.raw (BitVec.ofNat 32 i.ri.val)
  else .normal (visible v)

def ordinaryIssueOps (tag : Opcode) (o : AluSlotOptions) (i : IA64Tcg.Slot) : List IrValueInsn :=
  (if i.dst = 0 then [] else ordinaryValueOps tag o i) ++
  emitPacked o.valueCaps (ordinaryPackedNaTSpec (ordinaryNatSpec tag)
    i.dst i.r2 i.r3 o.masksClear o.masksSet o.masksDirty)

def fastIssueOps (tag : Opcode) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    Option (List IrValueInsn) := do
  let schedule ← fastValueSpec tag
  let kind ← fastNaTKindSpec tag
  return schedule.flatMap (irValueSpec o.valueCaps ∘ bindValueOp i) ++
    emitPacked o.valueCaps (fastPackedNatSpec kind i.dst i.r2 i.r3 i.qp
      o.masksClear o.masksSet o.readOrder)

structure Laws (sem : Semantics) where
  ordinary : ∀ (o : AluSlotOptions) (i : IA64Tcg.Slot) (v : Values),
    i.dst ≠ 0 → soundFacts o.masksClear o.masksSet v →
    ∃ next, execute v (ordinaryIssueOps sem.opcode o i) = some next ∧
      visible next =
        (fun r => if r = i.dst then sem.result i v else v (.gr r),
         fun r => if r = i.dst then sem.resultNaT i v else natBit v r)
  fast : ∀ (o : AluSlotOptions) (raw : Slot) (ip : Word) (index : BitVec 2) (v : Values)
    (ops : List IrValueInsn),
    let i := sdmRecord sem.opcode raw ip index
    fastIssueOps sem.opcode o i = some ops →
    i.dst ≠ 0 → i.dst.val < 32 → soundFacts o.masksClear o.masksSet v →
    ∃ next, execute v ops = some next ∧
      visible next =
        (fun r => if r = i.dst ∧ v (.pr i.qp) ≠ 0#64 then sem.result i v else v (.gr r),
         fun r => if r = i.dst ∧ v (.pr i.qp) ≠ 0#64 then sem.resultNaT i v else natBit v r)

def useBranchless (tag : Opcode) (o : AluSlotOptions) (i : IA64Tcg.Slot) : Bool :=
  decide (useFast i o) && (fastIssueOps tag o i).isSome

def bodyAdmission (tag : Opcode) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) (sof : BitVec 8) : Admission :=
  if useBranchless tag o i then .enter else selectedIssue i o (qualifier v i) sof

private theorem effectOfIssue (sem : Semantics) (laws : Laws sem) (o : AluSlotOptions)
    (raw : Slot) (ip : Word) (index : BitVec 2) (i : IA64Tcg.Slot)
    (coordinates : i = sdmRecord sem.opcode raw ip index) (v : Values) (sof : BitVec 8)
    (facts : predicateSound i.qp o.facts.predicate (qualifier v i))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (nats : soundFacts o.masksClear o.masksSet v)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (ir : List PublishedAluOp)
    (pub : publishSlot (expectedTail abi) o leave site
      (issueSpec o i (ordinaryIssueOps sem.opcode o i) (fastIssueOps sem.opcode o i)) = some ir) :
    executeChosen v (bodyAdmission sem.opcode o i v sof) (valuesOnly ir) = some (reference sem i v sof) := by
  by_cases specialized : useBranchless sem.opcode o i = true
  · have choices : useFast i o ∧ (fastIssueOps sem.opcode o i).isSome = true := by
      simpa [useBranchless] using specialized
    cases choice : fastIssueOps sem.opcode o i with
    | none => simp [choice] at choices
    | some ops =>
      have guarded : useFast i o := choices.1
      have staticDst : i.dst.val < 32 := by
        exact (Nat.max_lt.mp (Nat.max_lt.mp guarded.2.2.2).1).1
      have nonzero : i.dst ≠ 0 := by
        intro zero
        have h := guarded.2.2.1
        rw [zero] at h
        exact (Nat.lt_irrefl _ h)
      have accessible : writable i.dst sof := ⟨nonzero, .inl staticDst⟩
      simp only [issueSpec, choice, if_pos guarded, I29Effects.bodyPublished, Option.some.injEq] at pub
      subst ir
      have exactFast : ∃ next, execute v ops = some next ∧
          visible next =
            (fun r => if r = i.dst ∧ v (.pr i.qp) ≠ 0#64 then sem.result i v else v (.gr r),
             fun r => if r = i.dst ∧ v (.pr i.qp) ≠ 0#64 then sem.resultNaT i v else natBit v r) := by
        subst i
        exact laws.fast o raw ip index v ops choice nonzero staticDst nats
      obtain ⟨next, done, effect⟩ := exactFast
      rw [I29Effects.bodyValues]
      simp only [bodyAdmission, specialized, if_true, executeChosen, done, Option.map_some, effect]
      by_cases pred : v (.pr i.qp) ≠ 0#64
      · simp [reference, qualifier, accessible, pred, effect]
      · simp only [Option.map]
        rw [effect]
        simp [reference, qualifier, pred, visible]
  · have normal : issueSpec o i (ordinaryIssueOps sem.opcode o i) (fastIssueOps sem.opcode o i) =
        normalIssueSpec o i (ordinaryIssueOps sem.opcode o i) := by
      unfold issueSpec
      cases choice : fastIssueOps sem.opcode o i
      · rfl
      · have noFast : ¬ useFast i o := by simpa [useBranchless, choice] using specialized
        simp [noFast]
    rw [normal] at pub
    have admit : selectedIssue i o (qualifier v i) sof =
        architecturalAdmission (qualifier v i) i.dst sof i.ip i.raw (BitVec.ofNat 32 i.ri.val) :=
      entryMatches _ _ _ _ _ _ _ _ _ _ facts frameCache
    simp only [bodyAdmission, if_neg specialized, admit]
    by_cases pred : qualifier v i = true
    · by_cases access : writable i.dst sof
      · have ops := I29Effects.issuedValues (expectedTail abi) o leave site i
          (ordinaryIssueOps sem.opcode o i) (qualifier v i) facts pred ir pub
        obtain ⟨next, observed, effect⟩ := laws.ordinary o i v access.1 nats
        simp [architecturalAdmission, pred, access, reference, executeChosen, ops, observed, effect]
      · simp [architecturalAdmission, pred, access, reference, executeChosen]
    · have no : qualifier v i = false := Bool.eq_false_iff.mpr pred
      simp [architecturalAdmission, no, reference, executeChosen]

theorem slotEffects (sem : Semantics) (laws : Laws sem) (state : IA64Slot.State) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (o : AluSlotOptions) (v : Values)
    (sof : BitVec 8) (low high ip : Word) (index : BitVec 2)
    (defined : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format sem.opcode) low high index)
    (facts : predicateSound (sdmRecord sem.opcode (slotBits low high index) ip index).qp
      o.facts.predicate (qualifier v (sdmRecord sem.opcode (slotBits low high index) ip index)))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (nats : soundFacts o.masksClear o.masksSet v) :
    let d := sdmRecord sem.opcode (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cBundleSlotProgram state opt sem.opcode low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    ∃ pre body post : List PublishedAluOp,
      actual = some (pre ++ body ++ post) ∧
      pub (slotBefore d opt) = some pre ∧
      pub (issueSpec opt d (ordinaryIssueOps sem.opcode opt d) (fastIssueOps sem.opcode opt d)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      executeChosen v (bodyAdmission sem.opcode opt d v sof) (valuesOnly body) =
        some (reference sem d v sof) := by
  dsimp only
  let d := sdmRecord sem.opcode (slotBits low high index) ip index
  let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
  let pub := publishSlot (expectedTail abi) opt leave site
  let issue := issueSpec opt d (ordinaryIssueOps sem.opcode opt d) (fastIssueOps sem.opcode opt d)
  have source := (publishedOpcode sem.opcode state opt low high ip index host abi leave site).1 defined
  have factored : pub (bundleSlotProgramSpec state opt sem.opcode d) = do
      let pre ← pub (slotBefore d opt)
      let body ← pub issue
      let post ← pub (slotAfter state d opt)
      return pre ++ body ++ post := by
    have shape : bundleSlotProgramSpec state opt sem.opcode d =
        slotBefore d opt ++ (issue ++ slotAfter state d opt) := by
      simp only [bundleSlotProgramSpec, slotBefore, slotAfter, slotSpec, issue, ordinaryIssueOps,
        ordinaryValueOps, fastIssueOps, emitPacked, List.append_assoc]
    unfold pub
    rw [shape, I29Effects.publish_append_eq, I29Effects.publish_append_eq]
    simp only [Option.bind_assoc, List.append_assoc]
    cases publishSlot (expectedTail abi) opt leave site (slotBefore d opt) <;>
      cases publishSlot (expectedTail abi) opt leave site issue <;>
      cases publishSlot (expectedTail abi) opt leave site (slotAfter state d opt) <;> rfl
  have supported := source.2
  rw [source.1] at supported
  change (pub (bundleSlotProgramSpec state opt sem.opcode d)).isSome = true at supported
  rw [factored] at supported
  cases first : pub (slotBefore d opt)
  · simp [first, Option.bind] at supported
  · rename_i pre
    cases middle : pub issue
    · simp [first, middle, Option.bind] at supported
    · rename_i body
      cases last : pub (slotAfter state d opt)
      · simp [first, middle, last, Option.bind] at supported
      · rename_i post
        refine ⟨pre, body, post, ?_, first, middle, last, ?_⟩
        · rw [source.1]
          change pub (bundleSlotProgramSpec state opt sem.opcode d) = _
          rw [factored, first, middle, last]
          rfl
        · exact effectOfIssue sem laws opt _ _ _ d rfl v sof facts frameCache
            nats abi leave site body middle

end IA64Alu.ScalarEffects
