/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64Alu IA64Alu.ValueEffects IA64Simd FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open IA64Alu.I29Effects (Outcome executeChosen selectedIssue valuesOnly)

def avgSubOpcode : AverageSubForm → HelperOpcode
  | .bytes => .pavgsub1
  | .halfwords => .pavgsub2

def avgSubResult (form : AverageSubForm) (d : IA64Tcg.Slot) (v : Values) : Word :=
  sdmAverageSub form (ValueEffects.read v (grInput d.r2)) (ValueEffects.read v (grInput d.r3))

def avgSubNaT (d : IA64Tcg.Slot) (v : Values) : Bool := natBit v d.r2 || natBit v d.r3

def avgSubNaTOps (o : AluSlotOptions) (d : IA64Tcg.Slot) : List IrValueInsn :=
  emitPacked o.valueCaps (ordinaryPackedNaTSpec (.binary .base .left .right) d.dst d.r2 d.r3
    o.masksClear o.masksSet o.masksDirty)

-- The named pure helper reads both inputs before the i64 return is moved
-- to the destination. Its exact covered selectors are 2 and 3.
def helperStage (form : AverageSubForm) (d : IA64Tcg.Slot) (v : Values) : Values :=
  write (tcgAverageSub form (ValueEffects.read v (grInput d.r2)) (ValueEffects.read v (grInput d.r3)))
    v (.gr d.dst)

def executeAvgSub (form : AverageSubForm) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (v : Values) (sof : BitVec 8) : Option Outcome :=
  match selectedIssue d o (ScalarEffects.qualifier v d) sof with
  | .enter => executeChosen (helperStage form d v) .enter (avgSubNaTOps o d)
  | .skip => executeChosen v .skip []
  | .illegal ip raw slot => executeChosen v (.illegal ip raw slot) []

private theorem avgSubEffects (form : AverageSubForm) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (v : Values) (sof : BitVec 8)
    (facts : predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (sound : soundFacts o.masksClear o.masksSet v) :
    executeAvgSub form o d v sof = some (NormalScalarEffects.reference (avgSubResult form) avgSubNaT d v sof) := by
  have frame : selectedIssue d o (ScalarEffects.qualifier v d) sof =
      architecturalAdmission (ScalarEffects.qualifier v d) d.dst sof d.ip d.raw (BitVec.ofNat 32 d.ri.val) :=
    entryMatches _ _ _ _ _ _ _ _ _ _ facts frameCache
  unfold executeAvgSub
  rw [frame]
  by_cases pred : ScalarEffects.qualifier v d = true
  · by_cases access : writable d.dst sof
    · let stage := helperStage form d v
      have nats (r : AluGR) : natBit stage r = natBit v r := natStorageNotGR r _ v _
      have factsKept : soundFacts o.masksClear o.masksSet stage := by
        intro r
        exact (nats r).symm ▸ sound r
      obtain ⟨next, done, effect⟩ := packedBinaryResult o.valueCaps o.masksDirty d.dst d.r2 d.r3
        stage o.masksClear o.masksSet access.1 factsKept
      have checked : execute stage (avgSubNaTOps o d) = some next := done
      simp only [architecturalAdmission, NormalScalarEffects.reference, pred, Bool.not_true,
        Bool.false_eq_true, if_false, if_pos access, if_true, executeChosen]
      change (execute stage (avgSubNaTOps o d)).map (fun state => Outcome.normal (visible state)) = _
      rw [checked]
      simp [effect, sdNatOr, avgSubNaT, nats, stage, helperStage, write, avgSubResult, averageSub_matches, natStorageNotGR]
    · simp [architecturalAdmission, NormalScalarEffects.reference, pred, access, executeChosen]
  · have no : ScalarEffects.qualifier v d = false := Bool.eq_false_iff.mpr pred
    simp [architecturalAdmission, NormalScalarEffects.reference, no, executeChosen]

private theorem actualHelperOps (form : AverageSubForm) (abi : Abi) (site : Nat) (o : AluSlotOptions)
    (d : IA64Tcg.Slot) (live : d.dst ≠ 0) :
    body abi site (.helper (avgSubOpcode form)) o d =
      ((helper abi (16 * site + 13) .averageSubtract (match form with | .bytes => 2 | .halfwords => 3)
          d.r2 d.r3 d.imm).map (fun op => PublishedAluOp.bookkeeping (.generic op))) ++
      [.bookkeeping (.movI64 (.gr d.dst) (.simdResult (16 * site + 13)))] ++
      (avgSubNaTOps o d).map PublishedAluOp.value := by
  have dest : d.dst.val ≠ 0 := fun zero => live (Fin.ext zero)
  cases form <;> simp [body, packedData, avgSubOpcode, binaryBody, dataOps, selector, dest,
    avgSubNaTOps, emitPacked, List.append_assoc]

end IA64Simd.Emission

namespace IA64Simd.Emission
open IA64Alu IA64Alu.ValueEffects IA64Simd FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open IA64Alu.I29Effects (executeChosen selectedIssue valuesOnly slotBefore slotAfter)

private def averageWitness (form : AverageSubForm) : Word :=
  let width : Word := match form with | .bytes => 0 | .halfwords => 1
  (8#64 <<< 19#64) ||| (1#64 <<< 16#64) ||| (width <<< 15#64) |||
    (3#64 <<< 11#64) ||| (2#64 <<< 9#64)

def averageSubFamily : Prop :=
  (∀ form, mediaEncoding (media (.helper (avgSubOpcode form)))
    (1#64 <<< 52#64) (averageWitness form) 1) ∧
  ∀ (form : AverageSubForm) (s : IA64Slot.State) (o : AluSlotOptions) (v : Values) (sof : BitVec 8)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (low high ip : Word) (index : BitVec 2),
    let opcode := PackedOpcode.helper (avgSubOpcode form)
    let d := sdmMediaRecord (media opcode) (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt exit site
    let actual := cBundle host abi exit site opcode s o low high ip index
    mediaEncoding (media opcode) low high index →
    predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    ∃ pre issue post : List PublishedAluOp,
      pub (slotBefore d opt) = some pre ∧
      pub (normalIssueSpec opt d [valuePosition]) = some issue ∧
      pub (slotAfter s d opt) = some post ∧
      actual = some (replaceBody (body abi site opcode opt d) (pre ++ issue ++ post)) ∧
      (selectedIssue d opt (ScalarEffects.qualifier v d) sof = .enter →
        valuesOnly issue = [valuePosition] ∧
        body abi site opcode opt d =
          (helper abi (16 * site + 13) .averageSubtract (match form with | .bytes => 2 | .halfwords => 3)
            d.r2 d.r3 d.imm).map (fun op => PublishedAluOp.bookkeeping (.generic op)) ++
          [.bookkeeping (.movI64 (.gr d.dst) (.simdResult (16 * site + 13)))] ++
          (avgSubNaTOps opt d).map PublishedAluOp.value) ∧
      executeAvgSub form opt d v sof =
        some (NormalScalarEffects.reference (avgSubResult form) avgSubNaT d v sof)

theorem averageSubComplete : averageSubFamily := by
  classical
  constructor
  · intro form
    cases form <;>
      simp [mediaEncoding, mediaEncodingForm, media, helperMedia, avgSubOpcode, aBundleEncoding,
        formUnit, aUnit, aEncoding, slotBits, templateBits, validTemplate, templateUnit, averageWitness]
  · intro form s o v sof host abi exit site low high ip index
    dsimp only
    intro legal facts frameCache nats
    let opcode := PackedOpcode.helper (avgSubOpcode form)
    let d := sdmMediaRecord (media opcode) (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt exit site
    let issue := normalIssueSpec opt d [valuePosition]
    have source := bundlePublication opcode host abi exit site s o low high ip index
    change cBundle host abi exit site opcode s o low high ip index =
      (if mediaEncoding (media opcode) low high index then slot abi exit site opcode s opt d else none) ∧ _ at source
    rw [if_pos legal] at source
    have factored : pub (slotSpec s opt d [valuePosition] none) = do
        let pre ← pub (slotBefore d opt)
        let body ← pub issue
        let post ← pub (slotAfter s d opt)
        return pre ++ body ++ post := by
      unfold pub
      rw [I29Effects.sharedSlot, List.append_assoc, I29Effects.publish_append_eq, I29Effects.publish_append_eq]
      simp only [Option.bind_assoc, List.append_assoc]
      cases publishSlot (expectedTail abi) opt exit site (slotBefore d opt) <;>
        cases publishSlot (expectedTail abi) opt exit site issue <;>
        cases publishSlot (expectedTail abi) opt exit site (slotAfter s d opt) <;> rfl
    have live := slotSupported (expectedTail abi) s opt exit site d [valuePosition] none
    change (pub (slotSpec s opt d [valuePosition] none)).isSome = true at live
    rw [factored] at live
    cases first : pub (slotBefore d opt)
    · simp [first, Option.bind] at live
    · rename_i before
      cases middle : pub issue
      · simp [first, middle, Option.bind] at live
      · rename_i inside
        cases last : pub (slotAfter s d opt)
        · simp [first, middle, last, Option.bind] at live
        · rename_i after
          refine ⟨before, inside, after, first, middle, last, ?_, ?_,
            avgSubEffects form opt d v sof facts frameCache nats⟩
          · rw [source.1]
            change (pub (slotSpec s opt d [valuePosition] none)).map
              (replaceBody (body abi site opcode opt d)) = _
            rw [factored, first, middle, last]
            rfl
          · intro admitted
            have entry := entryMatches d.qp opt.facts.predicate (ScalarEffects.qualifier v d)
              d.dst sof opt.facts.checkedSof opt.cachedSof d.ip d.raw (BitVec.ofNat 32 d.ri.val)
              facts frameCache
            change (if taken _ _ then _ else _) = _ at entry
            have exactEntry : architecturalAdmission (ScalarEffects.qualifier v d) d.dst sof d.ip d.raw
                (BitVec.ofNat 32 d.ri.val) = .enter := entry.symm.trans admitted
            have selected : ScalarEffects.qualifier v d = true := by
              cases h : ScalarEffects.qualifier v d <;> simp [architecturalAdmission, h] at exactEntry ⊢
            have writableFrame : writable d.dst sof := by
              by_cases h : writable d.dst sof
              · exact h
              · simp [architecturalAdmission, selected, h] at exactEntry
            exact ⟨I29Effects.issuedValues (expectedTail abi) opt exit site d [valuePosition]
              (ScalarEffects.qualifier v d) facts selected inside middle,
              actualHelperOps form abi site opt d writableFrame.1⟩

end IA64Simd.Emission
