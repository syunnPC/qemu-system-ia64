/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.I29Effects

open FullDecodeSpec
open ValueEffects

def signedResult : ExtensionOpcode → Word → Word
  | .SXT1, word => (word.extractLsb' 0 8).signExtend 64
  | .SXT2, word => (word.extractLsb' 0 16).signExtend 64
  | .SXT4, word => (word.extractLsb' 0 32).signExtend 64
  | .ZXT1, word => (word.extractLsb' 0 8).zeroExtend 64
  | .ZXT2, word => (word.extractLsb' 0 16).zeroExtend 64
  | .ZXT4, word => (word.extractLsb' 0 32).zeroExtend 64

private theorem shifted (tag : ExtensionOpcode) (word : Word) :
    let n := BitVec.ofNat 64 (extensionSpec tag).width
    if (extensionSpec tag).signed then
      (word <<< (64#64 - n)).sshiftRight' (64#64 - n) = signedResult tag word
    else
      word &&& ((1#64 <<< n) - 1) = signedResult tag word := by
  cases tag <;> dsimp only [extensionSpec, signedResult, ite_true, Bool.false_eq_true, ite_false] <;> bv_decide

private theorem field (tag : ExtensionOpcode) (word : Word) :
    let n := BitVec.ofNat 64 (extensionSpec tag).width
    if (extensionSpec tag).signed then
      ValueEffects.sextract word 0 n = signedResult tag word
    else ValueEffects.extract word 0 n = signedResult tag word := by
  cases tag <;> dsimp only [extensionSpec, signedResult, ValueEffects.sextract, ValueEffects.extract,
    ite_true, Bool.false_eq_true, ite_false] <;> bv_decide

theorem valueEffect (caps : ValueCapabilities) (canSign : Nat → Bool) (tag : ExtensionOpcode)
    (values : Values) (dst : IA64Tcg.Reg) (src : ValueArgument) :
    execute values (extendValueSpec caps canSign (extensionSpec tag) (.gr dst) src) =
      some (write (signedResult tag (read values src)) values (.gr dst)) := by
  have packed := field tag (ValueEffects.read values src)
  have shifts := shifted tag (ValueEffects.read values src)
  cases sign : (extensionSpec tag).signed with
  | false =>
    simp only [sign, Bool.false_eq_true, ite_false] at packed shifts
    unfold extendValueSpec
    rw [sign]
    change execute values (if caps.supportsLowExtract (extensionSpec tag).width then _
      else _) = _
    split
    · simp only [execute, operate, Option.bind_some, packed]
    · simp only [execute, operate, Option.bind_some, readConst, shifts]
  | true =>
    simp only [sign, ite_true] at packed shifts
    unfold extendValueSpec
    rw [sign]
    change execute values (if canSign (extensionSpec tag).width then _ else _) = _
    split
    · simp only [execute, operate, Option.bind_some]
      rw [packed]
    · simp only [execute, operate, Option.bind_some, Option.bind, readConst, readGr, getWritten, overwrite]
      rw [shifts]

end IA64Alu.I29Effects

namespace IA64Alu.I29Effects

open FullDecodeSpec FullDecodeImplementation
open ValueEffects
open IA64GenericTail (Abi ExitOptions)
open IA64HelperEmitters (Host)

-- Vol. 2 page 2:135 permits an undefined data value when reading
-- an out-of-frame stacked GR. We model the selected value as the input
-- read observation. The source NaT is still propagated in all cases.
def readGR (v : Values) (r : IA64Tcg.Reg) : Word := if r = 0 then 0 else v (.gr r)

private theorem inputMatches (values : Values) (r : IA64Tcg.Reg) :
    ValueEffects.read values (grInput r) = readGR values r := by
  by_cases zero : r = 0 <;> simp [grInput, readGR, zero, ValueEffects.read]

def result (tag : ExtensionOpcode) (values : Values) (dst src : IA64Tcg.Reg) : Visible :=
  (fun r => if r = dst then signedResult tag (readGR values src) else values (.gr r),
    fun r => if r = dst then natBit values src else natBit values r)

theorem bodyEffects (tag : ExtensionOpcode) (sign : Nat → Bool) (d : IA64Tcg.Slot)
    (o : AluSlotOptions) (v : Values) (live : d.dst ≠ 0)
    (facts : soundFacts o.masksClear o.masksSet v) :
    ∃ final, execute v (extensionBodySpec sign tag d o) = some final ∧
      visible final = result tag v d.dst d.r3 := by
  let intermediate := write (signedResult tag (readGR v d.r3)) v (.gr d.dst)
  have sound : soundFacts o.masksClear o.masksSet intermediate := by
    intro r
    have h := natStorageNotGR r (signedResult tag (readGR v d.r3)) v d.dst
    rw [show natBit intermediate r = natBit v r from h]
    exact facts r
  obtain ⟨final, transfer, effect⟩ := unaryNaTCopy o.valueCaps o.masksDirty d.dst d.r3 d.r2
    intermediate o.masksClear o.masksSet live sound
  refine ⟨final, ?_, ?_⟩
  · simp only [extensionBodySpec, if_neg live, sequence]
    rw [valueEffect, inputMatches, Option.bind]
    exact transfer
  · rw [effect]
    refine Prod.ext ?_ ?_
    · funext r
      simp [sdCopy, intermediate, result, write]
    · funext r
      simp only [sdCopy, intermediate, result, natStorageNotGR]

def fieldNumber : ExtensionOpcode → BitVec 6
  | .SXT1 => 20
  | .SXT2 => 21
  | .SXT4 => 22
  | .ZXT1 => 16
  | .ZXT2 => 17
  | .ZXT4 => 18

-- SDM Vol. 3, I29. The register and predicate operands are read
-- directly from the independent raw field layout.
def assigned (tag : ExtensionOpcode) (low high : Word) (index : BitVec 2) : Prop :=
  let t := templateBits low
  let raw := slotBits low high index
  validTemplate t = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit t index = iUnit ∧
    raw.extractLsb' 37 4 = 0 ∧ raw.extractLsb' 33 3 = 0 ∧
      raw.extractLsb' 27 6 = fieldNumber tag

theorem admission (tag : ExtensionOpcode) (low high : Word) (index : BitVec 2) :
    assigned tag low high index ↔
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (extensionFormat tag) low high index := by
  cases tag <;> rfl

def rawDestination (raw : Slot) : IA64Tcg.Reg := (raw.extractLsb' 6 7).toFin
def rawSource (raw : Slot) : IA64Tcg.Reg := (raw.extractLsb' 20 7).toFin
def rawQualifier (raw : Slot) : IA64Tcg.Predicate := (raw.extractLsb' 0 6).toFin

private theorem fields (tag : ExtensionOpcode) (raw : Slot) (ip : Word) (i : BitVec 2) :
    let d := extensionFields tag raw ip i
    d.dst = rawDestination raw ∧ d.r3 = rawSource raw ∧ d.qp = rawQualifier raw ∧
      d.ip = ip ∧ d.raw = raw.zeroExtend 64 ∧
      d.ri.val = i.toNat % 3 := by
  have view (r2 : BitVec 8) (tail : BitVec 194) :
      let wire := 1#1 ++ iUnit.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ i.zeroExtend 8 ++
        (raw.extractLsb' 0 6).zeroExtend 8 ++ (raw.extractLsb' 6 7).zeroExtend 8 ++ r2 ++
        (raw.extractLsb' 20 7).zeroExtend 8 ++ tail
      wire.extractLsb' 210 7 = raw.extractLsb' 6 7 ∧
      wire.extractLsb' 194 7 = raw.extractLsb' 20 7 ∧
      wire.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧
      wire.extractLsb' 234 64 = ip ∧ wire.extractLsb' 298 64 = raw.zeroExtend 64 ∧
      wire.extractLsb' 226 2 = i := by
    dsimp only
    bv_decide
  cases tag <;>
    dsimp only [extensionFields, extensionFormat, emittedRecord, IA64Add.projectedADD,
      aRecord, aQualifier, aR1, aR3, reg, rawDestination, rawSource, rawQualifier, IA64Add.wireRI]
  all_goals
    obtain ⟨gr, src, qp, addr, source, slot⟩ := view _ _
    rw [gr, src, qp, addr, source, slot]
    exact ⟨rfl, rfl, rfl, rfl, rfl, rfl⟩

def reference (op : ExtensionOpcode) (v : Values) (pr : Bool) (sof : BitVec 8)
    (ip : Word) (raw : Slot) (index : BitVec 2) : Outcome :=
  let dst := rawDestination raw
  let src := rawSource raw
  if !pr then .normal (visible v)
  else if writable dst sof then .normal (result op v dst src)
  else .fault (visible v) ip (raw.zeroExtend 64) (index.zeroExtend 32)

-- Every legal I29 slot has an emitted sequence. Its qualified body
-- observes GR/NaT changes or the frame-fault request per Vol. 3. The
-- debugger and sequential traps use the shared publication.
theorem normalSlot (tag : ExtensionOpcode) (s : IA64Slot.State)
    (host : Host) (abi : Abi) (leave : ExitOptions) (site : Nat)
    (caps : Nat → Bool) (o : AluSlotOptions) (v : Values)
    (pr : IA64Tcg.Predicate → Bool) (sof : BitVec 8)
    (low high ip : Word) (index : BitVec 2) (legal : assigned tag low high index)
    (fact : predicateSound (rawQualifier (slotBits low high index)) o.facts.predicate
      (pr (rawQualifier (slotBits low high index))))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (natCache : soundFacts o.masksClear o.masksSet v) :
    let ctx := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let raw := slotBits low high index
    let d := extensionFields tag raw ip index
    let actual := (cExtensionSlot s ctx caps tag low high ip index).bind
      (publishSlot (sourceTail host abi) ctx leave site)
    ∃ before issue after : List PublishedAluOp,
      actual = some (before ++ issue ++ after) ∧
      publishSlot (expectedTail abi) ctx leave site (slotBefore d ctx) = some before ∧
      publishSlot (expectedTail abi) ctx leave site
        (normalIssueSpec ctx d (extensionBodySpec caps tag d ctx)) = some issue ∧
      publishSlot (expectedTail abi) ctx leave site (slotAfter s d ctx) = some after ∧
      executeChosen v (selectedIssue d ctx (pr (rawQualifier raw)) sof) (valuesOnly issue) =
        some (reference tag v (pr (rawQualifier raw)) sof ip raw index) := by
  dsimp only
  let ctx := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
  let raw := slotBits low high index
  let d := extensionFields tag raw ip index
  let use := pr (rawQualifier raw)
  let ops := extensionBodySpec caps tag d ctx
  let pub := publishSlot (expectedTail abi) ctx leave site
  have source := (publishedExtension tag s ctx low high ip index caps host abi leave site).1
    ((admission tag low high index).mp legal)
  have factored : pub (slotSpec s ctx d ops none) = do
      let before ← pub (slotBefore d ctx)
      let body ← pub (normalIssueSpec ctx d ops)
      let after ← pub (slotAfter s d ctx)
      return before ++ body ++ after := by
    unfold pub
    rw [sharedSlot, List.append_assoc, publish_append_eq, publish_append_eq]
    simp only [Option.bind_assoc, List.append_assoc]
    cases publishSlot (expectedTail abi) ctx leave site (slotBefore d ctx) <;>
      cases publishSlot (expectedTail abi) ctx leave site (normalIssueSpec ctx d ops) <;>
      cases publishSlot (expectedTail abi) ctx leave site (slotAfter s d ctx) <;> rfl
  have live := source.2
  rw [source.1] at live
  change (pub (slotSpec s ctx d ops none)).isSome = true at live
  rw [factored] at live
  cases first : pub (slotBefore d ctx)
  · simp [first, Option.bind] at live
  · rename_i before
    cases middle : pub (normalIssueSpec ctx d ops)
    · simp [first, middle, Option.bind] at live
    · rename_i body
      cases last : pub (slotAfter s d ctx)
      · simp [first, middle, last, Option.bind] at live
      · rename_i after
        refine ⟨before, body, after, ?_, first, middle, last, ?_⟩
        · rw [source.1]
          change pub (slotSpec s ctx d ops none) = _
          rw [factored, first, middle, last]
          rfl
        · have coords := fields tag raw ip index
          have dst : d.dst = rawDestination raw := coords.1
          have src : d.r3 = rawSource raw := coords.2.1
          have qp : d.qp = rawQualifier raw := coords.2.2.1
          have addr : d.ip = ip := coords.2.2.2.1
          have bits : d.raw = raw.zeroExtend 64 := coords.2.2.2.2.1
          have number : d.ri.val = index.toNat % 3 := coords.2.2.2.2.2
          have f : predicateSound d.qp ctx.facts.predicate use := by rw [qp]; exact fact
          have num : d.ri.val = index.toNat := by
            rw [number]
            exact Nat.mod_eq_of_lt ((admission tag low high index).mp legal).2.1
          have slot : BitVec.ofNat 32 d.ri.val = index.zeroExtend 32 := by
            rw [num]
            exact BitVec.ofNat_toNat 32 index
          have run : selectedIssue d ctx use sof =
              architecturalAdmission use d.dst sof ip (raw.zeroExtend 64) (index.zeroExtend 32) := by
            unfold selectedIssue
            rw [entryMatches _ _ _ _ _ _ _ _ _ _ f frameCache, addr, bits, slot]
          change executeChosen v (selectedIssue d ctx use sof) (valuesOnly body) =
            some (reference tag v use sof ip raw index)
          rw [run]
          by_cases yes : use = true
          · by_cases accessible : writable d.dst sof
            · have archOk : writable (rawDestination raw) sof := dst ▸ accessible
              have instructions := issuedValues (expectedTail abi) ctx leave site d ops use f yes body middle
              obtain ⟨next, h, effect⟩ := bodyEffects tag caps d ctx v accessible.1 natCache
              have step : executeChosen v .enter (valuesOnly body) =
                  some (.normal (result tag v d.dst d.r3)) := by
                unfold executeChosen
                rw [instructions]
                change (execute v (extensionBodySpec caps tag d ctx)).map _ = _
                rw [h]
                change some (Outcome.normal (visible next)) = _
                rw [effect]
              rw [show architecturalAdmission use d.dst sof ip (raw.zeroExtend 64) (index.zeroExtend 32) =
                Admission.enter from by simp [architecturalAdmission, yes, accessible], step]
              simp only [reference, yes, Bool.not_true, Bool.false_eq_true, if_false, archOk, if_true, dst, src]
            · have archFault : ¬writable (rawDestination raw) sof := dst ▸ accessible
              simp [architecturalAdmission, executeChosen, reference, yes, accessible, archFault]
          · have no : use = false := Bool.eq_false_iff.mpr yes
            simp [architecturalAdmission, executeChosen, reference, no]


-- MII supplies an I slot at physical index 1, bits 86:46.
-- Every width/signedness gets an independent legal decode witness.
def exampleHigh (tag : ExtensionOpcode) : Word := (fieldNumber tag).zeroExtend 64 <<< 9#64

def Family (signed : Bool) : Prop :=
  (∀ (tag : ExtensionOpcode), (extensionSpec tag).signed = signed → assigned tag 0 (exampleHigh tag) 1) ∧
  ∀ (tag : ExtensionOpcode), (extensionSpec tag).signed = signed →
  ∀ (s : IA64Slot.State)
    (host : Host) (abi : Abi) (leave : ExitOptions) (site : Nat)
    (caps : Nat → Bool) (o : AluSlotOptions) (v : Values)
    (pr : IA64Tcg.Predicate → Bool) (sof : BitVec 8)
    (low high ip : Word) (index : BitVec 2),
    assigned tag low high index →
    predicateSound (rawQualifier (slotBits low high index)) o.facts.predicate
      (pr (rawQualifier (slotBits low high index))) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    let ctx := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let raw := slotBits low high index
    let d := extensionFields tag raw ip index
    let actual := (cExtensionSlot s ctx caps tag low high ip index).bind
      (publishSlot (sourceTail host abi) ctx leave site)
    ∃ before issue after : List PublishedAluOp,
      actual = some (before ++ issue ++ after) ∧
      publishSlot (expectedTail abi) ctx leave site (slotBefore d ctx) = some before ∧
      publishSlot (expectedTail abi) ctx leave site
        (normalIssueSpec ctx d (extensionBodySpec caps tag d ctx)) = some issue ∧
      publishSlot (expectedTail abi) ctx leave site (slotAfter s d ctx) = some after ∧
      executeChosen v (selectedIssue d ctx (pr (rawQualifier raw)) sof) (valuesOnly issue) =
        some (reference tag v (pr (rawQualifier raw)) sof ip raw index)

theorem family (signed : Bool) : Family signed := by
  constructor
  · intro tag _
    cases tag <;> unfold assigned exampleHigh fieldNumber <;> decide
  · intro tag _ s host abi leave site caps o v pr sof low high ip index law fact frameCache natCache
    exact normalSlot tag s host abi leave site caps o v pr sof low high ip index law fact frameCache natCache

theorem signedFamily : Family true := family true
theorem zeroFamily : Family false := family false

end IA64Alu.I29Effects
