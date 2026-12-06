/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Add FullDecodeSpec FullDecodeImplementation

private theorem nativeFirstKeys (psr nat0 nat1 : Word) (group deferred : Bool)
    (valid : IA64Slot.SDM.ri psr < 3) :
    let flags := cNativeFlags psr nat0 nat1 group deferred
    cEntryRi flags = IA64Slot.SDM.ri psr ∧
    cKeyIc flags = IA64Slot.SDM.collecting psr ∧
    cKeyDebug flags = IA64Slot.SDM.instructionDebug psr ∧
    cKeyStep flags = psr.getLsbD 40 ∧
    cKeyVirtual flags = psr.getLsbD 36 ∧
    cKeySuppress flags = ((psr &&& IA64Suppression.suppressionMask) != 0) ∧
    cKeyNatClear flags = ((nat0 ||| nat1) == 0) := by
  simp only [cNativeFlags, cEntryRi, cKeyIc, cKeyDebug, cKeyStep, cKeyVirtual, cKeySuppress, cKeyNatClear,
    IA64Slot.SDM.ri, IA64Slot.SDM.collecting, IA64Slot.SDM.instructionDebug, IA64Suppression.suppressionMask] at *
  bv_decide

private theorem start_slot_number (tag : IA64Alu.Opcode) (raw : FullDecodeSpec.Slot)
    (ip : Word) (index : BitVec 2) (valid : index < 3) :
    (realSlot (IA64Alu.sdmRecord tag raw ip index).ri).number = index.setWidth 64 := by
  have possible : index = 0 ∨ index = 1 ∨ index = 2 := by bv_decide
  rcases possible with zero | one | two
  · subst index
    rfl
  · subst index
    rfl
  · subst index
    rfl

theorem a1a5FirstSlotFacts (tag : IA64Alu.Opcode) (low high : Word) (index : BitVec 2)
    (s : Joined α) (deferred va pa : Bool)
    (valid : index < 3) (restart : IA64Slot.SDM.ri s.control.psr = index.setWidth 64) :
    let key := cKeyFromState s deferred
    let bundle := cNativePc s.control
    let i := IA64Alu.sdmRecord tag (slotBits low high index) bundle index
    let context := cFirstContext key va pa (templateAddStop (templateBits low) index)
    EntryFacts s i context ∧ IA64Tcg.Sound s.data i ((IA64Tcg.newFlow (cKeyNatClear key)).facts i) ∧
    cEntryRi key = (realSlot i.ri).number ∧
    context.singleStepFlag = s.control.psr.getLsbD 40 ∧
    context.virtualAddress = s.control.psr.getLsbD 36 ∧
    context.trackSuppression = ((s.control.psr &&& IA64Suppression.suppressionMask) != 0) := by
  intro key bundle i context
  have bounded : IA64Slot.SDM.ri s.control.psr < 3 := by
    rw [restart]
    bv_decide
  obtain ⟨ri, ic, debug, step, virtual, suppression, natClear⟩ :=
    nativeFirstKeys s.control.psr (s.data.natWord 0) (s.data.natWord 1)
      s.control.groupStart deferred bounded
  have slot := start_slot_number tag (slotBits low high index) bundle index valid
  have installed : (setEntry s.control (realSlot i.ri)).psr = s.control.psr := by
    change IA64Slot.SDM.withRI s.control.psr (realSlot i.ri).number = s.control.psr
    exact (IA64Slot.riUnchanged s.control.psr (realSlot i.ri).number (restart.trans slot.symm)).symm
  refine ⟨⟨rfl, ?_, ?_, ?_, ?_⟩, ?_, ri.trans (restart.trans slot.symm), step, virtual, suppression⟩
  · intro n known
    have chosen : cEntryRi key = n := Option.some.inj known
    exact ri.symm.trans chosen
  · intro n known
    have chosen : cKeyIc key = n := Option.some.inj known
    rw [installed]
    exact ic.symm.trans chosen
  · intro impossible _
    cases impossible
  · intro _
    rw [installed]
    exact debug
  · apply IA64Tcg.Flow.soundAt
    apply IA64Tcg.freshEntry_sound
    intro selected
    exact natClear.symm.trans selected

theorem firstA1A5Boundary (tag : IA64Alu.Opcode) (low high : Word) (index : BitVec 2)
    (s : Joined α) (deferred : Bool) (model : AddressModel)
    (nativeMode : s.control.psr.getLsbD 34 = false)
    (valid : index < 3) (restart : IA64Slot.SDM.ri s.control.psr = index.setWidth 64)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index) :
    let key := cKeyFromState s deferred
    let ip := cNativePc s.control
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let next := IA64Slot.SDM.successor ip (realSlot i.ri) false
    let facts := (IA64Tcg.newFlow (cKeyNatClear key)).facts i
    let c := cFirstContext key (cVaImplemented model next.bundle) (cPaImplemented model next.bundle)
      (templateAddStop (templateBits low) index)
    cNativeTb s deferred = some (ip, key) ∧
    cEntryRi key = (realSlot i.ri).number ∧
    c.vaImplemented = SDM.vaImplemented model next.bundle ∧
    c.paImplemented = SDM.paImplemented model next.bundle ∧
    IA64Alu.selected tag low high ip index ∧
    ∃ inputs, OperandChoice s.data i inputs ∧
      IA64Alu.sourceBundleStep tag low high ip index s facts c =
        IA64Alu.sdmBundleStep tag low high ip index s inputs c := by
  intro key ip i next facts c
  obtain ⟨control, data, first, _⟩ :=
    a1a5FirstSlotFacts tag low high index s deferred
      (cVaImplemented model next.bundle) (cPaImplemented model next.bundle) valid restart
  have active : cNativeTb s deferred = some (ip, key) := by
    unfold cNativeTb
    rw [if_neg]
    intro wrongMode
    generalize s.control.psr = psr at nativeMode wrongMode
    bv_decide
  refine ⟨active, first, vaImplementedMatches model next.bundle, paImplementedMatches model next.bundle, ?_⟩
  exact IA64Alu.sdmBundleRefines tag low high ip index s facts c encoding data control

theorem firstA1A5Illegal (tag : IA64Alu.Opcode) (low high : Word) (index : BitVec 2)
    (s : Joined α) (deferred : Bool) (model : AddressModel) (cfg : Before)
    (valid : index < 3) (restart : IA64Slot.SDM.ri s.control.psr = index.setWidth 64)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index) :
    let key := cKeyFromState s deferred
    let ip := cNativePc s.control
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let next := IA64Slot.SDM.successor ip (realSlot i.ri) false
    let facts := (IA64Tcg.newFlow (cKeyNatClear key)).facts i
    let c := cFirstContext key (cVaImplemented model next.bundle) (cPaImplemented model next.bundle)
      (templateAddStop (templateBits low) index)
    let stopped := expectedStopped s i c
    let before := beforeFromBoundary cfg stopped
    sdmTargetFault s i → nativeOrdinary before → ip &&& 15 = 0 →
    cfg.iva &&& 0x7fff = 0 → (SDM.collecting before.psr = true ∨ cfg.iva ≠ 0) →
    IA64Alu.sourceBundleStep tag low high ip index s facts c =
      .fault stopped .illegal ⟨ip, (realSlot i.ri).number⟩ i.raw ∧
    emittedAluEntry tag low high ip index s facts c cfg =
      some (SDM.illegalEntry {before with lastSuccessfulBundle := s.control.lastSuccess}
        ⟨ip, (realSlot i.ri).number.setWidth 32, i.raw⟩) := by
  intro key ip i next facts c stopped before target native ipAlign ivaAlign vector
  obtain ⟨control, data, _⟩ :=
    a1a5FirstSlotFacts tag low high index s deferred
      (cVaImplemented model next.bundle) (cPaImplemented model next.bundle) valid restart
  have present := (IA64Alu.decodeComplete tag low high ip index).2.mpr encoding
  have decoded := IA64Alu.decodedRecord_eq tag low high ip index present
  have stop := emittedStop_matches (templateBits low) index encoding.1
  have srcData : IA64Tcg.Sound s.data
      (IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index)) facts := by
    rw [decoded]
    exact data
  have srcControl : EntryFacts s
      (IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index))
      {c with stopAfter := cStop (templateBits low) index} := by
    rw [decoded, stop]
    exact control
  exact alu_slot_illegal_deliverable tag low high ip index s facts c cfg present srcData srcControl
    target native ipAlign ivaAlign vector

theorem firstA1A5Retirement (tag : IA64Alu.Opcode) (low high : Word) (index : BitVec 2)
    (s : Joined α) (deferred : Bool) (model : AddressModel)
    (valid : index < 3) (restart : IA64Slot.SDM.ri s.control.psr = index.setWidth 64)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index) :
    let key := cKeyFromState s deferred
    let ip := cNativePc s.control
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let slot := realSlot i.ri
    let next := IA64Slot.SDM.successor ip slot false
    let facts := (IA64Tcg.newFlow (cKeyNatClear key)).facts i
    let c := cFirstContext key (cVaImplemented model next.bundle) (cPaImplemented model next.bundle)
      (templateAddStop (templateBits low) index)
    let issued := setEntry s.control slot
    let qualified := IA64Tcg.SDM.qualified s.data i.qp
    s.control.psr.getLsbD 34 = false →
    IA64Slot.SDM.instructionDebug issued.psr = false →
    c.trackSuppression = false →
    s.control.psr.getLsbD 40 = false →
    (if s.control.psr.getLsbD 36 then SDM.vaImplemented model next.bundle
     else SDM.paImplemented model next.bundle) = true →
    (qualified = true → IA64Tcg.SDM.legalTarget s.data i.dst = true) →
    (qualified = true → IA64Tcg.SDM.definedSources s.data i (IA64Alu.operation tag)) →
    let data := if qualified then IA64Tcg.SDM.operate s.data i (IA64Alu.operation tag) else s.data
    let control := IA64Slot.SDM.restart
      {issued with lastSuccess := IA64Slot.SDM.success issued ip} ip slot false
    IA64Alu.sourceBundleStep tag low high ip index s facts c =
      .retirement ⟨data, control⟩ qualified (templateAddStop (templateBits low) index) := by
  intro key ip i slot next facts c issued qualified _ debug suppress step implemented legal _
  obtain ⟨control, data, _, ss, virtual, _⟩ :=
    a1a5FirstSlotFacts tag low high index s deferred
      (cVaImplemented model next.bundle) (cPaImplemented model next.bundle) valid restart
  have chosen := (IA64Alu.decodeComplete tag low high ip index).2.mpr encoding
  have decoded := IA64Alu.decodedRecord_eq tag low high ip index chosen
  have stopped := emittedStop_matches (templateBits low) index encoding.1
  have stepFalse : c.singleStepFlag = false := ss.trans step
  have address : (if c.virtualAddress then c.vaImplemented else c.paImplemented) = true := by
    change (if c.virtualAddress then cVaImplemented model next.bundle
      else cPaImplemented model next.bundle) = true
    rw [virtual, vaImplementedMatches, paImplementedMatches]
    exact implemented
  have source : IA64Alu.sourceBundleStep tag low high ip index s facts c =
      referenceSlot s i (IA64Tcg.sdStep s.data i (IA64Alu.operation tag)) c := by
    unfold IA64Alu.sourceBundleStep
    rw [decoded, stopped]
    change emittedSlot s i (IA64Alu.chosenData tag s.data i facts) c = _
    rw [emittedSlot_eq _ _ _ _ control, IA64Alu.chosenData_eq _ _ _ _ data]
  rw [source]
  have clean : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
  have noTrap : (c.trapDynamic || c.singleStepFlag ||
      !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = false := by
    have dynamic : c.trapDynamic = false := rfl
    simp only [dynamic, stepFalse, address, Bool.or_self, Bool.not_true]
  have deactivate :
      (c.trackSuppression && (savedAtEntry issued c.trackSuppression).savedSuppression != 0) =
        false := by simp [suppress]
  have dataCase : IA64Tcg.SDM.qualified s.data i.qp = qualified := rfl
  unfold referenceSlot IA64Tcg.sdStep IA64Tcg.SDM.prepare
  change (if IA64Slot.SDM.instructionDebug issued.psr = true then _ else _) = _
  rw [debug]
  simp only [Bool.false_eq_true, if_false, clean.1, clean.2.1, clean.2.2.1, clean.2.2.2]
  rw [dataCase]
  cases taken : qualified
  · simp only [taken, Bool.not_false, if_true, IA64Tcg.finish, referenceRetire, deactivate,
      noTrap, Bool.false_and, Bool.false_eq_true, if_false, savedAtEntry, suppress] <;> rfl
  · have enabled := legal taken
    simp only [taken, Bool.not_true, Bool.false_eq_true, if_false, if_true, enabled, Bool.or_self,
      IA64Tcg.finish, referenceRetire, deactivate, noTrap, Bool.false_and, savedAtEntry, suppress] <;> rfl

theorem firstA1A5IllegalSentinel (tag : IA64Alu.Opcode) (low high : Word) (index : BitVec 2)
    (s : Joined α) (deferred : Bool) (model : AddressModel) (cfg : Before)
    (valid : index < 3) (restart : IA64Slot.SDM.ri s.control.psr = index.setWidth 64)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index) :
    let key := cKeyFromState s deferred
    let ip := cNativePc s.control
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let next := IA64Slot.SDM.successor ip (realSlot i.ri) false
    let facts := (IA64Tcg.newFlow (cKeyNatClear key)).facts i
    let c := cFirstContext key (cVaImplemented model next.bundle) (cPaImplemented model next.bundle)
      (templateAddStop (templateBits low) index)
    let stopped := expectedStopped s i c
    let before := beforeFromBoundary cfg stopped
    sdmTargetFault s i → nativeOrdinary before →
    SDM.collecting before.psr = false → cfg.iva = 0 →
    IA64Alu.sourceBundleStep tag low high ip index s facts c =
      .fault stopped .illegal ⟨ip, (realSlot i.ri).number⟩ i.raw ∧
    emittedAluEntry tag low high ip index s facts c cfg =
      some ⟨ip, before.psr, before.isr,
        if before.icInFlight then none else some before.saved, before.cfle, false⟩ := by
  intro key ip i next facts c stopped before target native noCollect noIva
  obtain ⟨control, data, _⟩ :=
    a1a5FirstSlotFacts tag low high index s deferred
      (cVaImplemented model next.bundle) (cPaImplemented model next.bundle) valid restart
  have present := (IA64Alu.decodeComplete tag low high ip index).2.mpr encoding
  have decoded := IA64Alu.decodedRecord_eq tag low high ip index present
  have stop := emittedStop_matches (templateBits low) index encoding.1
  have srcData : IA64Tcg.Sound s.data
      (IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index)) facts := by
    rw [decoded]
    exact data
  have srcControl : EntryFacts s
      (IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index))
      {c with stopAfter := cStop (templateBits low) index} := by
    rw [decoded, stop]
    exact control
  have request := alu_slot_illegal_requests tag low high ip index s facts c present srcData srcControl target
  refine ⟨request, ?_⟩
  unfold emittedAluEntry
  rw [request]
  have live := (nativeOrdinary_matches before).mpr native
  simp only [frame_fault_code, fromSlotRequest]
  let fault : Fault := ⟨ip, (realSlot i.ri).number.setWidth 32, i.raw⟩
  change (cDispatch before (cRaise fault)).map (observe before) = _
  have select : (cRaise fault).exceptionIndex = cIllegalNumber.setWidth 32 ∧
      cNativeOrdinary before := by
    rw [raise_packet]
    exact ⟨rfl, live⟩
  unfold cDispatch
  rw [if_pos select, raise_packet]
  have sentinel : cSentinel before.psr before.iva :=
    (sentinel_matches _ _).mpr ⟨noCollect, noIva⟩
  unfold cDelivery
  rw [if_pos sentinel]
  rfl

theorem firstOptimizedADDAgrees (low high : Word) (index : BitVec 2)
    (s : Joined α) (deferred : Bool) (model : AddressModel)
    (valid : index < 3) (restart : IA64Slot.SDM.ri s.control.psr = index.setWidth 64)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format .ADD) low high index) :
    let key := cKeyFromState s deferred
    let ip := cNativePc s.control
    let i := IA64Alu.sdmRecord .ADD (slotBits low high index) ip index
    let next := IA64Slot.SDM.successor ip (realSlot i.ri) false
    let facts := (IA64Tcg.newFlow (cKeyNatClear key)).facts i
    let c := cFirstContext key (cVaImplemented model next.bundle) (cPaImplemented model next.bundle)
      (templateAddStop (templateBits low) index)
    s.control.psr.getLsbD 34 = false →
    IA64OptimizedSlot.sourceOptimizedAddBundle low high ip index s facts c =
      IA64Alu.sourceBundleStep .ADD low high ip index s facts c := by
  intro key ip i next facts c _
  let decoded := IA64Alu.emittedRecord (IA64Alu.decode .ADD low high ip index)
  obtain ⟨_, data, _⟩ :=
    a1a5FirstSlotFacts .ADD low high index s deferred
      (cVaImplemented model next.bundle) (cPaImplemented model next.bundle) valid restart
  have present := (IA64Alu.decodeComplete .ADD low high ip index).2.mpr encoding
  have sound : IA64Tcg.Sound s.data decoded facts := by
    dsimp only [decoded]
    rw [IA64Alu.decodedRecord_eq .ADD low high ip index present]
    exact data
  unfold IA64OptimizedSlot.sourceOptimizedAddBundle IA64Alu.sourceBundleStep
  dsimp only
  change emittedSlot s decoded (IA64OptimizedSlot.sourceOptimizedAdd s.data decoded facts) _ =
    emittedSlot s decoded (IA64Alu.chosenData .ADD s.data decoded facts) _
  rw [IA64OptimizedSlot.sourceOptimizedAdd_eq]
  rw [IA64OptimizedSlot.dataEffects _ _ s.data decoded facts .ADD
    IA64OptimizedSlot.registerTemp none sound
    (fun _ _ => IA64OptimizedSlot.closedOrdinaryAdd _ _)
    (fun _ _ => IA64OptimizedSlot.closedBranchlessAdd _ _)]

end IA64ExceptionEntry
