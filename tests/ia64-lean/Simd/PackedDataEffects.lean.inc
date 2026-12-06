/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64Alu IA64Alu.ValueEffects IA64Simd FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open IA64Alu.I29Effects (Outcome executeChosen selectedIssue valuesOnly slotBefore slotAfter)

def packedNaT (d : IA64Tcg.Slot) (v : Values) : Bool := natBit v d.r2 || natBit v d.r3

def packedNaTOps (o : AluSlotOptions) (d : IA64Tcg.Slot) : List IrValueInsn :=
  emitPacked o.valueCaps (ordinaryPackedNaTSpec (.binary .base .left .right) d.dst d.r2 d.r3
    o.masksClear o.masksSet o.masksDirty)

-- Preserve the architectural register and NaT store between the data
-- operation and the NaT update. Data-operation temporaries are local.
def executePackedEffects (data : Values → Option Word) (o : AluSlotOptions)
    (d : IA64Tcg.Slot) (v : Values) (sof : BitVec 8) : Option Outcome :=
  match selectedIssue d o (ScalarEffects.qualifier v d) sof with
  | .enter => (data v).bind fun result =>
    executeChosen (write result v (.gr d.dst)) .enter (packedNaTOps o d)
  | .skip => executeChosen v .skip []
  | .illegal ip raw slot => executeChosen v (.illegal ip raw slot) []

private theorem packedEffects (data : Values → Option Word) (result : IA64Tcg.Slot → Values → Word) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (v : Values) (sof : BitVec 8)
    (facts : predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (sound : soundFacts o.masksClear o.masksSet v)
    (dataMatches : writable d.dst sof → data v = some (result d v)) :
    executePackedEffects data o d v sof = some (NormalScalarEffects.reference result packedNaT d v sof) := by
  have frame : selectedIssue d o (ScalarEffects.qualifier v d) sof =
      architecturalAdmission (ScalarEffects.qualifier v d) d.dst sof d.ip d.raw (BitVec.ofNat 32 d.ri.val) :=
    entryMatches _ _ _ _ _ _ _ _ _ _ facts frameCache
  unfold executePackedEffects
  rw [frame]
  by_cases pred : ScalarEffects.qualifier v d = true
  · by_cases access : writable d.dst sof
    · let stage := write (result d v) v (.gr d.dst)
      have nats (r : AluGR) : natBit stage r = natBit v r := natStorageNotGR r _ v _
      have factsKept : soundFacts o.masksClear o.masksSet stage := by
        intro r
        exact (nats r).symm ▸ sound r
      obtain ⟨next, done, effect⟩ := packedBinaryResult o.valueCaps o.masksDirty d.dst d.r2 d.r3
        stage o.masksClear o.masksSet access.1 factsKept
      have checked : execute stage (packedNaTOps o d) = some next := done
      simp only [architecturalAdmission, NormalScalarEffects.reference, pred, Bool.not_true,
        Bool.false_eq_true, if_false, if_pos access, if_true, executeChosen, dataMatches access, Option.bind]
      change (execute stage (packedNaTOps o d)).map (fun state => Outcome.normal (visible state)) = _
      rw [checked]
      simp [effect, sdNatOr, packedNaT, nats, stage, write, natStorageNotGR]
    · simp [architecturalAdmission, NormalScalarEffects.reference, pred, access, executeChosen]
  · have no : ScalarEffects.qualifier v d = false := Bool.eq_false_iff.mpr pred
    simp [architecturalAdmission, NormalScalarEffects.reference, no, executeChosen]

def packedReference (opcode : PackedOpcode) (d : IA64Tcg.Slot) (v : Values) : Word :=
  mediaSdmValue (media opcode) (dataGR v d.r2) (dataGR v d.r3) d.imm

def packedDataContract (opcode : PackedOpcode) (abi : Abi) (site : Nat)
    (runData : Values → IA64Tcg.Reg → List SlotBookkeeping → Option Word) : Prop :=
  ∀ (s : IA64Slot.State) (o : AluSlotOptions) (v : Values) (sof : BitVec 8)
    (host : IA64HelperEmitters.Host) (exit : ExitOptions)
    (low high ip : Word) (index : BitVec 2),
    let d := sdmMediaRecord (media opcode) (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt exit site
    let data := packedData abi (16 * site + 13) d (opt.valueCaps.supportsLowExtract 32) opcode
    let actual := cBundle host abi exit site opcode s o low high ip index
    mediaEncoding (media opcode) low high index →
    predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    ∃ pre issue post : List PublishedAluOp,
      pub (slotBefore d opt) = some pre ∧
      pub (normalIssueSpec opt d [valuePosition]) = some issue ∧
      pub (slotAfter s d opt) = some post ∧
      actual = some (replaceBody (data.map .bookkeeping ++ (packedNaTOps opt d).map .value)
        (pre ++ issue ++ post)) ∧
      (selectedIssue d opt (ScalarEffects.qualifier v d) sof = .enter →
        valuesOnly issue = [valuePosition] ∧ writable d.dst sof) ∧
      executePackedEffects (fun state => runData state d.dst data) opt d v sof =
        some (NormalScalarEffects.reference (packedReference opcode) packedNaT d v sof)

private theorem packedDataComplete (opcode : PackedOpcode) (abi : Abi) (site : Nat)
    (runData : Values → IA64Tcg.Reg → List SlotBookkeeping → Option Word)
    (realizes : ∀ (opt : AluSlotOptions) (d : IA64Tcg.Slot) (v : Values) (sof : BitVec 8),
      mediaImmediateValid (media opcode) d.imm → writable d.dst sof →
      runData v d.dst (packedData abi (16 * site + 13) d (opt.valueCaps.supportsLowExtract 32) opcode) =
        some (packedReference opcode d v)) :
    packedDataContract opcode abi site runData := by
    classical
    intro s o v sof host exit low high ip index
    dsimp only
    intro legal facts frameCache nats
    let d := sdmMediaRecord (media opcode) (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt exit site
    let issue := normalIssueSpec opt d [valuePosition]
    have valid : mediaImmediateValid (media opcode) d.imm :=
      sdmMediaImmediateValid (media opcode) (slotBits low high index)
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
            packedEffects _ _ opt d v sof facts frameCache nats (realizes opt d v sof valid)⟩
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
              (ScalarEffects.qualifier v d) facts selected inside middle, writableFrame⟩

end IA64Simd.Emission

namespace IA64Simd.Emission

open IA64Alu
open IA64GenericTail (Abi)

theorem averagePackedEffects (halfword : Bool) (abi : Abi) (site : Nat) :
    packedDataContract (.average halfword) abi site scalarDataResult := by
  apply packedDataComplete
  intro opt d v sof _ writableFrame
  have live : d.dst.val ≠ 0 := fun zero => writableFrame.1 (Fin.ext zero)
  exact averageDataResult AluLabel v (16 * site + 13) halfword d.dst d.r2 d.r3 d.imm live


end IA64Simd.Emission

namespace IA64Simd.Emission

open IA64Alu IA64Simd FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi)

private def averageBundleHigh (halfword roundAway : Bool) : Word :=
  (8#64 <<< 19#64) ||| (1#64 <<< 16#64) |||
  ((if halfword then 1#64 else 0) <<< 15#64) ||| (2#64 <<< 11#64) |||
  ((if roundAway then 3#64 else 2) <<< 9#64)

def averageFamily : Prop :=
  (∀ halfword roundAway : Bool, ∃ low high : Word, ∃ index : BitVec 2,
    let form := media (.average halfword)
    let d := sdmMediaRecord form (slotBits low high index) 0 index
    mediaEncoding form low high index ∧ d.imm = (if roundAway then 1 else 0)) ∧
  ∀ (halfword : Bool) (abi : Abi) (site : Nat),
    packedDataContract (.average halfword) abi site scalarDataResult

theorem averageComplete : averageFamily := by
  constructor
  · intro halfword roundAway
    refine ⟨1#64 <<< 52#64, averageBundleHigh halfword roundAway, 1, ?_⟩
    cases halfword <;> cases roundAway <;> constructor
    all_goals first
      | decide
      | simp [mediaEncoding, mediaEncodingForm, media, aBundleEncoding, formUnit, aUnit,
          aEncoding, slotBits, templateBits, validTemplate, templateUnit, averageBundleHigh]
  · exact averagePackedEffects

end IA64Simd.Emission
