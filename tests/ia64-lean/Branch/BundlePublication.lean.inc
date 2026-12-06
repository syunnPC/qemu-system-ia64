/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open FullDecodeSpec (Observation aBundle aLongBundle templateBits aBundleEncoding longBundleEncoding)
open FullDecodeImplementation

-- The instruction record keeps the L slot as the exception source.
-- The outer loop supplies the X slot separately as completionSlot.
def prepareObservation (x : PrepareInputs) (wire : Observation) (completion : BitVec 2)
    (kind : BranchKind) : PrepareInputs :=
  let qp := wire.extractLsb' 218 6
  let complete := { x.complete with
    sourceIp := cLongAddress wire
    displacement := cLongImmediate wire
    completionSlot := completion.zeroExtend 8 }
  { x with
    complete := complete
    qp := ⟨qp.toNat, qp.isLt⟩
    raw := (cLongRaw wire).zeroExtend 64
    slot := cLongFaultSlot wire
    kind := kind }

def targetReg (wire : Observation) : Fin 8 :=
  ⟨(wire.extractLsb' 162 3).toNat, (wire.extractLsb' 162 3).isLt⟩

def decodedSlot (emit : SelectedInputs → CompleteResult) (x : SelectedInputs)
    (wire : Observation) (completion : BitVec 2) (stop : Bool)
    (kind : BranchKind) : Option CompleteResult :=
  if wire.getLsbD 394 then
    some (emit {x with prepare := prepareObservation x.prepare wire completion kind, stop := stop})
  else none

theorem shortStop (low : Word) (index : BitVec 2)
    (valid : FullDecodeSpec.validTemplate (templateBits low) = true) :
    cStop ((cTemplate low).setWidth 5) index = B1.sdmStop (templateBits low) index := by
  have template : (cTemplate low).setWidth 5 = templateBits low := by
    rw [bundleTemplate_matches]; simp
  rw [template]
  generalize templateBits low = t at valid ⊢
  dsimp only [cStop, B1.sdmStop, FullDecodeSpec.validTemplate] at *
  bv_decide

def shortPublication : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2),
  let actual := decodedSlot (cSelected host abi site) x (bundleBR_COND low high ip index)
    index (cStop ((cTemplate low).setWidth 5) index) .short
  let expected := decodedSlot (selected abi site) x
    (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.relative 0)) low high ip index) index (B1.sdmStop (templateBits low) index) .short
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.relative 0)) low high index → actual.isSome = true)

theorem shortSlotPublication : shortPublication := by
  intro host abi site x low high ip index
  obtain ⟨equalWire, present⟩ := BR_COND_complete low high ip index
  by_cases admit : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.relative 0)) low high index
  · have live := present.mpr admit
    have stop := shortStop low index admit.1
    rw [← equalWire, stop]
    simp only [decodedSlot, live, if_true, selectedPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (bundleBR_COND low high ip index).getLsbD 394 = false := by
      cases live : (bundleBR_COND low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

def indirectPublication : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2),
  let wire := bundleBR_INDIRECT low high ip index
  let inSpec := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.indirect 32 0)) low high ip index
  let actual := decodedSlot (cSelected host abi site) x wire index
    (cStop ((cTemplate low).setWidth 5) index) (.indirect (targetReg wire))
  let expected := decodedSlot (selected abi site) x inSpec index (B1.sdmStop (templateBits low) index)
    (.indirect (targetReg inSpec))
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.indirect 32 0)) low high index → actual.isSome = true)

theorem indirectSlotPublication : indirectPublication := by
  intro host abi site x low high ip index
  obtain ⟨equalWire, present⟩ := BR_INDIRECT_complete low high ip index
  by_cases admit : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.indirect 32 0)) low high index
  · have live := present.mpr admit
    have stop := shortStop low index admit.1
    rw [← equalWire, stop]
    simp only [decodedSlot, live, if_true, selectedPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (bundleBR_INDIRECT low high ip index).getLsbD 394 = false := by
      cases live : (bundleBR_INDIRECT low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

def longPublication : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2),
  let actual := decodedSlot (cSelected host abi site) x (bundleBRL_COND low high ip index)
    (cLongCompletion low high ip index) (cLongStop low high ip index) .long
  let expected := decodedSlot (selected abi site) x
    (aLongBundle lUnit xUnit .brlCond low high ip index) 2 (decide (templateBits low = 5)) .long
  actual = expected ∧ (longBundleEncoding .brlCond low high index → actual.isSome = true)

theorem longSlotPublication : longPublication := by
  intro host abi site x low high ip index
  obtain ⟨equalWire, present⟩ := BRL_COND_withFeature.1 low high ip index
  by_cases admit : longBundleEncoding .brlCond low high index
  · have live := present.mpr admit
    obtain ⟨_, _, slot, stop⟩ := BRL_COND_legal low high ip index admit
    rw [← equalWire, slot, stop]
    simp only [decodedSlot, live, if_true, selectedPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (bundleBRL_COND low high ip index).getLsbD 394 = false := by
      cases live : (bundleBRL_COND low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

def countedPublication (kind : CountedKind) (branchType : BitVec 3)
    (decode : Word → Word → Word → BitVec 2 → Observation) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2),
  let actual := decodedSlot (cCountedSelected host abi site kind) x (decode low high ip index)
    index (cStop ((cTemplate low).setWidth 5) index) .short
  let expected := decodedSlot (countedSelected abi site kind) x
    (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.relative branchType)) low high ip index)
    index (B1.sdmStop (templateBits low) index) .short
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.relative branchType)) low high index → actual.isSome = true)

private theorem countedOfBundle (kind : CountedKind) (branchType : BitVec 3)
    (decode : Word → Word → Word → BitVec 2 → Observation)
    (correct : FullDecodeSpec.BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.relative branchType)) decode) : countedPublication kind branchType decode := by
  intro host abi site x low high ip index
  obtain ⟨equalWire, present⟩ := correct low high ip index
  by_cases admit : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.relative branchType)) low high index
  · have live := present.mpr admit
    have stop := shortStop low index admit.1
    rw [← equalWire, stop]
    simp only [decodedSlot, live, if_true, countedSelectedPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (decode low high ip index).getLsbD 394 = false := by
      cases live : (decode low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

theorem cexitSlotPublication : countedPublication .cexit 6 bundleBR_CEXIT :=
  countedOfBundle .cexit 6 _ BR_CEXIT_complete

theorem wexitSlotPublication : countedPublication .wexit 2 bundleBR_WEXIT :=
  countedOfBundle .wexit 2 _ BR_WEXIT_complete

theorem wtopSlotPublication : countedPublication .wtop 3 bundleBR_WTOP :=
  countedOfBundle .wtop 3 _ BR_WTOP_complete

theorem ctopSlotPublication : countedPublication .ctop 7 bundleBR_CTOP :=
  countedOfBundle .ctop 7 _ BR_CTOP_complete

def cloopPublication : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2),
  let actual := decodedSlot (cCloopSelected host abi site) x (bundleBR_CLOOP low high ip index)
    index (cStop ((cTemplate low).setWidth 5) index) .short
  let expected := decodedSlot (cloopSelected abi site) x
    (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.relative 5)) low high ip index)
    index (B1.sdmStop (templateBits low) index) .short
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.relative 5)) low high index → actual.isSome = true)

theorem cloopSlotPublication : cloopPublication := by
  intro host abi site x low high ip index
  obtain ⟨equalWire, present⟩ := BR_CLOOP_complete low high ip index
  by_cases admit : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.relative 5)) low high index
  · have live := present.mpr admit
    have stop := shortStop low index admit.1
    rw [← equalWire, stop]
    simp only [decodedSlot, live, if_true, cloopSelectedPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (bundleBR_CLOOP low high ip index).getLsbD 394 = false := by
      cases live : (bundleBR_CLOOP low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

def currentPublication (kind : CurrentKind) (major : BitVec 6) (branchType : BitVec 3)
    (decode : Word → Word → Word → BitVec 2 → Observation) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2),
  let wire := decode low high ip index
  let inSpec := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.indirect major branchType)) low high ip index
  let actual := decodedSlot (cCurrentSelected host abi site kind (targetReg wire)) x wire
    index (cStop ((cTemplate low).setWidth 5) index) .short
  let expected := decodedSlot (currentSelected abi site kind (targetReg inSpec)) x inSpec
    index (B1.sdmStop (templateBits low) index) .short
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.indirect major branchType)) low high index → actual.isSome = true)

private theorem currentOfBundle (kind : CurrentKind) (major : BitVec 6) (branchType : BitVec 3)
    (decode : Word → Word → Word → BitVec 2 → Observation)
    (correct : FullDecodeSpec.BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.indirect major branchType)) decode) : currentPublication kind major branchType decode := by
  intro host abi site x low high ip index
  obtain ⟨equalWire, present⟩ := correct low high ip index
  by_cases admit : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.indirect major branchType)) low high index
  · have live := present.mpr admit
    have stop := shortStop low index admit.1
    rw [← equalWire, stop]
    simp only [decodedSlot, live, if_true, currentSelectedPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (decode low high ip index).getLsbD 394 = false := by
      cases live : (decode low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

theorem iaSlotPublication : currentPublication .ia 32 1 bundleBR_IA :=
  currentOfBundle .ia 32 1 _ BR_IA_complete

theorem retSlotPublication : currentPublication .ret 33 4 bundleBR_RET :=
  currentOfBundle .ret 33 4 _ BR_RET_complete

def linkReg (wire : Observation) : Fin 8 :=
  ⟨(wire.extractLsb' 170 3).toNat, (wire.extractLsb' 170 3).isLt⟩

def shortCallKind (direct : Bool) (wire : Observation) : CallKind :=
  if direct then .direct false else .indirect (targetReg wire)

def callPublication (direct : Bool)
    (decode : Word → Word → Word → BitVec 2 → Observation) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2),
  let wire := decode low high ip index
  let inSpec := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.call direct)) low high ip index
  let actual := decodedSlot (cCallSelected host abi site (shortCallKind direct wire) (linkReg wire))
    x wire index (cStop ((cTemplate low).setWidth 5) index) .short
  let expected := decodedSlot (callSelected abi site (shortCallKind direct inSpec) (linkReg inSpec))
    x inSpec index (B1.sdmStop (templateBits low) index) .short
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.branch (.call direct)) low high index → actual.isSome = true)

private theorem callOfBundle (direct : Bool)
    (decode : Word → Word → Word → BitVec 2 → Observation)
    (correct : FullDecodeSpec.BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.call direct)) decode) : callPublication direct decode := by
  intro host abi site x low high ip index
  obtain ⟨equalWire, present⟩ := correct low high ip index
  by_cases admit : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.branch (.call direct)) low high index
  · have live := present.mpr admit
    have stop := shortStop low index admit.1
    rw [← equalWire, stop]
    simp only [decodedSlot, live, if_true, callSelectedPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (decode low high ip index).getLsbD 394 = false := by
      cases live : (decode low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

theorem callSlotPublication : callPublication true bundleBR_CALL :=
  callOfBundle true _ BR_CALL_complete

theorem callIndirectSlotPublication : callPublication false bundleBR_CALL_INDIRECT :=
  callOfBundle false _ BR_CALL_INDIRECT_complete

def longCallPublication : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (x : SelectedInputs) (low high ip : Word) (index : BitVec 2),
  let wire := bundleBRL_CALL low high ip index
  let inSpec := aLongBundle lUnit xUnit .brlCall low high ip index
  let actual := decodedSlot (cCallSelected host abi site (.direct true) (linkReg wire)) x wire
    (cLongCompletion low high ip index) (cLongStop low high ip index) .long
  let expected := decodedSlot (callSelected abi site (.direct true) (linkReg inSpec)) x inSpec
    2 (decide (templateBits low = 5)) .long
  actual = expected ∧ (longBundleEncoding .brlCall low high index → actual.isSome = true)

theorem longCallSlotPublication : longCallPublication := by
  intro host abi site x low high ip index
  obtain ⟨equalWire, present⟩ := BRL_CALL_withFeature.1 low high ip index
  by_cases admit : longBundleEncoding .brlCall low high index
  · have live := present.mpr admit
    obtain ⟨_, _, slot, stop⟩ := BRL_CALL_legal low high ip index admit
    rw [← equalWire, slot, stop]
    simp only [decodedSlot, live, if_true, callSelectedPublication, Option.isSome_some,
      and_self, implies_true]
  · have dead : (bundleBRL_CALL low high ip index).getLsbD 394 = false := by
      cases live : (bundleBRL_CALL low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admit (present.mp live))
    rw [← equalWire]
    simp only [decodedSlot, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admit impossible)⟩

end IA64Branch.ChainEmission
