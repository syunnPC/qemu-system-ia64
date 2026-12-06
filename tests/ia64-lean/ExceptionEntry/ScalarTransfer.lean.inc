/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Add FullDecodeSpec FullDecodeImplementation

private theorem scalarNextEntryAfterIssue (s t : Joined α) (i j : IA64Tcg.Slot) (c : Context)
    (op : IA64Tcg.Alu) (flow : IA64Tcg.Flow) (executed trackIipa icModified va pa stop : Bool)
    (initial : IA64Tcg.Flow.Sound s.data flow)
    (entry : EntryFacts s i c)
    (noSuppression : c.trackSuppression = false)
    (sameBundle : j.ip = i.ip)
    (adjacent : IA64Slot.SDM.successor i.ip (realSlot i.ri) false =
      ⟨j.ip, (realSlot j.ri).number⟩)
    (reached : sdmBodyAfterDebug { s with control := setEntry s.control (realSlot i.ri) }
      i (IA64Tcg.sdStep s.data i op) c =
      .retirement t executed c.stopAfter) :
    let following := cFollowingScalarContext c (realSlot j.ri).number trackIipa icModified va pa stop
    EntryFacts t j following ∧ IA64Tcg.Flow.Sound t.data (IA64Tcg.nextFlow flow op i) := by
  let slot := realSlot i.ri
  let entered := setEntry s.control slot
  let body := IA64Tcg.sdStep s.data i op
  have retired : ∃ data, IA64Tcg.Reaches body data ∧ t.data = data ∧
      t.control = IA64Slot.SDM.restart
        {entered with lastSuccess := IA64Slot.SDM.success entered i.ip} i.ip slot false := by
    change sdmBodyAfterDebug { s with control := entered } i body c = _ at reached
    generalize body = outcome at reached ⊢
    simp only [sdmBodyAfterDebug, savedAtEntry, noSuppression, Bool.false_eq_true, if_false] at reached
    cases outcome with
    | fault => contradiction
    | committed data =>
      simp only [referenceRetire, noSuppression, Bool.false_and, Bool.false_eq_true, if_false] at reached
      by_cases trap : (c.trapDynamic || c.singleStepFlag ||
          !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = true
      · rw [if_pos trap] at reached
        contradiction
      · rw [if_neg trap] at reached
        cases reached
        exact ⟨data, Or.inl rfl, rfl, rfl⟩
    | nullified data =>
      simp only [referenceRetire, noSuppression, Bool.false_and, Bool.false_eq_true, if_false] at reached
      by_cases trap : (c.trapDynamic || c.singleStepFlag ||
          !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = true
      · rw [if_pos trap] at reached
        contradiction
      · rw [if_neg trap] at reached
        cases reached
        exact ⟨data, Or.inr rfl, rfl, rfl⟩
  obtain ⟨data, bodyReached, output, control⟩ := retired
  obtain ⟨projection, legal⟩ := IA64Tcg.reachedProjection s.data data i op body rfl bodyReached
  have nextData : IA64Tcg.Flow.Sound t.data (IA64Tcg.nextFlow flow op i) := by
    rw [output, projection]
    exact IA64Tcg.stepPreservesFacts s.data i op flow initial legal
  have nextControl : t.control =
      { entered with
        lastSuccess := IA64Slot.SDM.success entered i.ip
        ip := j.ip
        psr := IA64Slot.SDM.withRI entered.psr (realSlot j.ri).number } := by
    rw [control]
    unfold IA64Slot.SDM.restart
    rw [adjacent]
  have ri : IA64Slot.SDM.ri t.control.psr = (realSlot j.ri).number := by
    rw [nextControl]
    exact psrInstalledRI entered (realSlot j.ri)
  have flags : ∀ (psr bits : Word), bits < 4 →
      let after := IA64Slot.SDM.withRI (IA64Slot.SDM.withRI psr bits) bits
      IA64Slot.SDM.collecting after = IA64Slot.SDM.collecting psr ∧
        IA64Slot.SDM.instructionDebug after = IA64Slot.SDM.instructionDebug psr := by
    intro psr bits small
    simp only [IA64Slot.SDM.withRI, IA64Slot.SDM.collecting, IA64Slot.SDM.instructionDebug]
    bv_decide
  have projectedFlags :
      IA64Slot.SDM.collecting (setEntry t.control (realSlot j.ri)).psr =
        IA64Slot.SDM.collecting entered.psr ∧
      IA64Slot.SDM.instructionDebug (setEntry t.control (realSlot j.ri)).psr =
        IA64Slot.SDM.instructionDebug entered.psr := by
    rw [nextControl]
    exact flags entered.psr (realSlot j.ri).number (slotIndexBound (realSlot j.ri))
  obtain ⟨ic, debug⟩ := projectedFlags
  refine ⟨⟨congrArg IA64Slot.State.ip nextControl, ?_, ?_, ?_, ?_⟩, nextData⟩
  · intro n h
    exact ri.trans (Option.some.inj h)
  · intro n h
    exact ic.trans (entry.collecting n h)
  · intro _ collected
    have old := ic.symm.trans collected
    rw [nextControl, sameBundle]
    simp [IA64Slot.SDM.success, old]
  · intro static
    exact (entry.debug static).trans debug.symm

private theorem completeScalarFollowingSlot (first second : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s t : Joined α) (flow : IA64Tcg.Flow) (c : Context)
    (executed trackIipa icModified va pa : Bool)
    (indexValid : index < 2)
    (secondEncoded : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format second) low high (index + 1))
    (flowSound : IA64Tcg.Flow.Sound s.data flow) :
    let i := IA64Alu.sdmRecord first (slotBits low high index) ip index
    let j := IA64Alu.sdmRecord second (slotBits low high (index + 1)) ip (index + 1)
    let current := {c with stopAfter := templateAddStop (templateBits low) index}
    let following := cFollowingScalarContext c (realSlot j.ri).number trackIipa icModified va pa
      (templateAddStop (templateBits low) (index + 1))
    let updated := IA64Tcg.nextFlow flow (IA64Alu.operation first) i
    EntryFacts s i current →
    c.trackSuppression = false →
    sdmBodyAfterDebug { s with control := setEntry s.control (realSlot i.ri) }
      i (IA64Tcg.sdStep s.data i (IA64Alu.operation first)) current =
      .retirement t executed current.stopAfter →
    EntryFacts t j following ∧ IA64Tcg.Flow.Sound t.data updated ∧
      IA64Alu.sourceBundleStep second low high ip (index + 1) t (updated.facts j) following =
        IA64Alu.sdmBundleStep second low high ip (index + 1) t (representedOperands t.data j) following := by
  intro i j current following updated initial noSuppression retired
  have adjacent : IA64Slot.SDM.successor i.ip (realSlot i.ri) false =
      ⟨j.ip, (realSlot j.ri).number⟩ := by
    have either : index = 0 ∨ index = 1 := by bv_decide
    rcases either with h | h <;> subst index <;> rfl
  obtain ⟨nextEntry, nextData⟩ := scalarNextEntryAfterIssue s t i j current (IA64Alu.operation first) flow
    executed trackIipa icModified va pa (templateAddStop (templateBits low) (index + 1))
    flowSound initial noSuppression rfl adjacent retired
  change EntryFacts t j following at nextEntry
  refine ⟨nextEntry, nextData, ?_⟩
  have nextPresent := (IA64Alu.decodeComplete second low high ip (index + 1)).2.mpr secondEncoded
  have nextDecoded := IA64Alu.decodedRecord_eq second low high ip (index + 1) nextPresent
  have nextStop := emittedStop_matches (templateBits low) (index + 1) secondEncoded.1
  unfold IA64Alu.sourceBundleStep IA64Alu.sdmBundleStep
  rw [nextDecoded, nextStop]
  change emittedSlot t j (IA64Alu.chosenData second t.data j (updated.facts j)) following = _
  rw [emittedSlot_eq _ _ _ _ nextEntry,
    IA64Alu.chosenData_eq _ _ _ _ (IA64Tcg.Flow.soundAt _ _ _ nextData)]
  rfl

theorem successiveScalarSlots (first second : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s t : Joined α) (flow : IA64Tcg.Flow) (c : Context)
    (executed trackIipa icModified va pa : Bool)
    (indexValid : index < 2)
    (firstEncoded : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format first) low high index)
    (secondEncoded : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format second) low high (index + 1))
    (flowSound : IA64Tcg.Flow.Sound s.data flow) :
    let i := IA64Alu.sdmRecord first (slotBits low high index) ip index
    let j := IA64Alu.sdmRecord second (slotBits low high (index + 1)) ip (index + 1)
    let current := {c with stopAfter := templateAddStop (templateBits low) index}
    let following := cFollowingScalarContext c (realSlot j.ri).number trackIipa icModified va pa
      (templateAddStop (templateBits low) (index + 1))
    let updated := IA64Tcg.nextFlow flow (IA64Alu.operation first) i
    EntryFacts s i current →
    c.trackSuppression = false →
    IA64Alu.sourceBundleStep first low high ip index s (flow.facts i) c =
      .retirement t executed current.stopAfter →
    EntryFacts t j following ∧ IA64Tcg.Flow.Sound t.data updated ∧
      IA64Alu.sourceBundleStep second low high ip (index + 1) t (updated.facts j) following =
        IA64Alu.sdmBundleStep second low high ip (index + 1) t (representedOperands t.data j) following := by
  intro i j current following updated initial noSuppression retired
  have present := (IA64Alu.decodeComplete first low high ip index).2.mpr firstEncoded
  have decoded := IA64Alu.decodedRecord_eq first low high ip index present
  have firstStop := emittedStop_matches (templateBits low) index firstEncoded.1
  have currentEq : IA64Alu.sourceBundleStep first low high ip index s (flow.facts i) c =
      referenceSlot s i (IA64Tcg.sdStep s.data i (IA64Alu.operation first)) current := by
    unfold IA64Alu.sourceBundleStep
    rw [decoded, firstStop]
    change emittedSlot s i (IA64Alu.chosenData first s.data i (flow.facts i)) current = _
    rw [emittedSlot_eq _ _ _ _ initial,
      IA64Alu.chosenData_eq _ _ _ _ (IA64Tcg.Flow.soundAt _ _ _ flowSound)]
  have untilRetired := currentEq.symm.trans retired
  have admitted : IA64Slot.SDM.instructionDebug (setEntry s.control (realSlot i.ri)).psr = false := by
    cases enabled : IA64Slot.SDM.instructionDebug (setEntry s.control (realSlot i.ri)).psr
    · rfl
    · simp only [referenceSlot, enabled, if_true] at untilRetired
      contradiction
  have afterIssue : sdmBodyAfterDebug { s with control := setEntry s.control (realSlot i.ri) }
      i (IA64Tcg.sdStep s.data i (IA64Alu.operation first)) current =
      .retirement t executed current.stopAfter := by
    simpa only [referenceSlot, admitted, Bool.false_eq_true, if_false, sdmBodyAfterDebug]
      using untilRetired
  exact completeScalarFollowingSlot first second low high ip index s t flow c executed
    trackIipa icModified va pa indexValid secondEncoded flowSound initial noSuppression afterIssue

theorem successiveScalarSlotsAfterDebug (first second : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s t : Joined α) (flow : IA64Tcg.Flow) (c : Context)
    (executed trackIipa icModified va pa : Bool)
    (cfg : Before) (breakpoints : Breakpoints)
    (ipAligned : ip &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0)
    (indexValid : index < 2)
    (firstEncoded : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format first) low high index)
    (secondEncoded : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format second) low high (index + 1))
    (flowSound : IA64Tcg.Flow.Sound s.data flow) :
    let i := IA64Alu.sdmRecord first (slotBits low high index) ip index
    let j := IA64Alu.sdmRecord second (slotBits low high (index + 1)) ip (index + 1)
    let current := {c with stopAfter := templateAddStop (templateBits low) index}
    let following := cFollowingScalarContext c (realSlot j.ri).number trackIipa icModified va pa
      (templateAddStop (templateBits low) (index + 1))
    let updated := IA64Tcg.nextFlow flow (IA64Alu.operation first) i
    let issued := { s with control := setEntry s.control (realSlot i.ri) }
    let before := beforeFromBoundary cfg issued
    EntryFacts s i current →
    c.trackSuppression = false →
    IA64Slot.SDM.instructionDebug issued.control.psr = true →
    SDM.instructionDebugGate ip before.psr breakpoints = false →
    sourceAfterDebugReturn cfg breakpoints first
      (IA64Alu.emittedRecord (IA64Alu.decode first low high ip index)) (flow.facts i)
      {c with stopAfter := cStop (templateBits low) index}
      (IA64Alu.sourceBundleStep first low high ip index s (flow.facts i) c) =
      some (.retirement t executed current.stopAfter) →
    EntryFacts t j following ∧ IA64Tcg.Flow.Sound t.data updated ∧
      IA64Alu.sourceBundleStep second low high ip (index + 1) t (updated.facts j) following =
        IA64Alu.sdmBundleStep second low high ip (index + 1) t (representedOperands t.data j) following := by
  intro i j current following updated issued before initial noSuppression debug noMatch retired
  have continued :=
    a1a5DebugHelperReturns first low high ip index s (flow.facts i) c cfg breakpoints
      firstEncoded (IA64Tcg.Flow.soundAt _ _ _ flowSound) initial ipAligned ivaAligned debug noMatch
  have afterIssue : sdmBodyAfterDebug issued i
      (IA64Tcg.sdStep s.data i (IA64Alu.operation first)) current =
        .retirement t executed current.stopAfter := by
    exact Option.some.inj (continued.symm.trans retired)
  exact completeScalarFollowingSlot first second low high ip index s t flow c executed
    trackIipa icModified va pa indexValid secondEncoded flowSound initial noSuppression afterIssue

theorem freshSuccessiveScalarSlots (first second : IA64Alu.Opcode) (low high : Word)
    (index : BitVec 2) (s t : Joined α) (deferred executed : Bool) (model : AddressModel)
    (indexValid : index < 2) (restart : IA64Slot.SDM.ri s.control.psr = index.setWidth 64)
    (firstEncoded : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format first) low high index)
    (secondEncoded : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format second) low high (index + 1)) :
    let ip := cNativePc s.control
    let key := cKeyFromState s deferred
    let flow := IA64Tcg.newFlow (cKeyNatClear key)
    let i := IA64Alu.sdmRecord first (slotBits low high index) ip index
    let j := IA64Alu.sdmRecord second (slotBits low high (index + 1)) ip (index + 1)
    let next := IA64Slot.SDM.successor ip (realSlot j.ri) false
    let current := cFirstContext key (cVaImplemented model ip) (cPaImplemented model ip)
      (templateAddStop (templateBits low) index)
    let following := cFollowingScalarContext current (realSlot j.ri).number (cKeyIc key) false
      (cVaImplemented model next.bundle) (cPaImplemented model next.bundle)
      (templateAddStop (templateBits low) (index + 1))
    let updated := IA64Tcg.nextFlow flow (IA64Alu.operation first) i
    s.control.psr.getLsbD 34 = false →
    current.trackSuppression = false →
    IA64Alu.sourceBundleStep first low high ip index s (flow.facts i) current =
      .retirement t executed current.stopAfter →
    cNativeTb s deferred = some (ip, key) ∧
    EntryFacts t j following ∧ IA64Tcg.Flow.Sound t.data updated ∧
      IA64Alu.sourceBundleStep second low high ip (index + 1) t (updated.facts j) following =
        IA64Alu.sdmBundleStep second low high ip (index + 1) t (representedOperands t.data j) following := by
  intro ip key flow i j next current following updated native untracked reached
  have index3 : index < 3 := by bv_decide
  obtain ⟨entry, _, _, _, _, _⟩ := a1a5FirstSlotFacts first low high index s deferred
    (cVaImplemented model ip) (cPaImplemented model ip) index3 restart
  have key_sound : cKeyNatClear key = IA64Tcg.lookupNatClear s.data := by
    change cKeyNatClear (cNativeFlags s.control.psr (s.data.natWord 0) (s.data.natWord 1)
      s.control.groupStart deferred) = IA64Tcg.lookupNatClear s.data
    simp only [cKeyNatClear, cNativeFlags, IA64Tcg.lookupNatClear]
    generalize s.control.psr = psr
    generalize s.data.natWord 0 = loNat
    generalize s.data.natWord 1 = hiNat
    generalize s.control.groupStart = group
    bv_decide
  have sound : IA64Tcg.Flow.Sound s.data flow :=
    IA64Tcg.freshEntry_sound _ _ fun isClear => key_sound.symm.trans isClear
  have active := (firstA1A5Boundary first low high index s deferred model
    native index3 restart firstEncoded).1
  refine ⟨active, ?_⟩
  exact successiveScalarSlots first second low high ip index s t flow current
    executed (cKeyIc key) false (cVaImplemented model next.bundle) (cPaImplemented model next.bundle)
    indexValid firstEncoded secondEncoded sound entry untracked reached

def successiveScalarSlotPaths :=
  And.intro (@successiveScalarSlots)
    (And.intro (@freshSuccessiveScalarSlots) (@successiveScalarSlotsAfterDebug))

end IA64ExceptionEntry
