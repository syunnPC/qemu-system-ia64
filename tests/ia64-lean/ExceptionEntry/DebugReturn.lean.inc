/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Add FullDecodeSpec FullDecodeImplementation

def sourceBodyAfterDebug (issued : Joined α) (i : IA64Tcg.Slot) (body : IA64Tcg.Outcome α)
    (c : Context) : Boundary α :=
  let saved := captureSuppression issued.control c.trackSuppression
  let slot := realSlot i.ri
  match body with
  | .fault kind ip ri raw data =>
    .fault ⟨data, emitFaultIP saved ip⟩ kind ⟨ip, (realSlot ri).number⟩ raw
  | .committed data => sourceRetire ⟨data, saved⟩ i.ip slot true c
  | .nullified data => sourceRetire ⟨data, saved⟩ i.ip slot false c

def sdmBodyAfterDebug (issued : Joined α) (i : IA64Tcg.Slot) (body : IA64Tcg.Outcome α)
    (c : Context) : Boundary α :=
  let saved := savedAtEntry issued.control c.trackSuppression
  let slot := realSlot i.ri
  match body with
  | .fault kind ip ri raw data => faultBoundary ⟨data, saved⟩ kind ip ri raw
  | .committed data => referenceRetire ⟨data, saved⟩ i.ip slot true c
  | .nullified data => referenceRetire ⟨data, saved⟩ i.ip slot false c

theorem bodyAfterDebugMatches (s : Joined α) (i : IA64Tcg.Slot) (body : IA64Tcg.Outcome α)
    (c : Context) (entry : EntryFacts s i c) :
    let issued := { s with control := setEntry s.control (realSlot i.ri) }
    sourceBodyAfterDebug issued i body c = sdmBodyAfterDebug issued i body c := by
  let slot := realSlot i.ri
  let entered := setEntry s.control slot
  let afterSave := savedAtEntry entered c.trackSuppression
  have ip : afterSave.ip = i.ip := by
    cases tracking : c.trackSuppression <;> simpa [afterSave, savedAtEntry, tracking] using entry.atIp
  have ri : IA64Slot.SDM.ri afterSave.psr = slot.number := by
    cases tracking : c.trackSuppression <;>
      simpa [afterSave, savedAtEntry, tracking] using psrInstalledRI s.control slot
  have ic : ∀ v, c.knownIC = some v → IA64Slot.SDM.collecting afterSave.psr = v := by
    cases tracking : c.trackSuppression <;>
      simpa [afterSave, savedAtEntry, tracking] using entry.collecting
  have share : c.record = false → IA64Slot.SDM.collecting afterSave.psr = true →
      afterSave.lastSuccess = i.ip &&& ~~~15#64 := by
    cases tracking : c.trackSuppression <;>
      simpa [afterSave, savedAtEntry, tracking] using entry.shared
  simp only [sourceBodyAfterDebug, sdmBodyAfterDebug, captureSuppression_eq]
  cases body with
  | committed data => exact sourceRetire_eq ⟨data, afterSave⟩ i.ip slot true c ip ri ic share
  | nullified data => exact sourceRetire_eq ⟨data, afterSave⟩ i.ip slot false c ip ri ic share
  | fault _ _ _ _ _ => rfl

def sourceAfterDebugReturn (cfg : Before) (breakpoints : Breakpoints) (tag : IA64Alu.Opcode)
    (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts) (c : Context) (boundary : Boundary α) :
    Option (Boundary α) :=
  match boundary with
  | .debug issued address =>
    let before := beforeFromBoundary cfg issued
    let pending : Fault := ⟨address.bundle, address.slot.setWidth 32, 0⟩
    if (cInstructionDebug before pending breakpoints).isNone then
      some (sourceBodyAfterDebug issued i (IA64Alu.chosenData tag issued.data i facts) c)
    else none
  | _ => none

theorem a1a5DebugHelperReturns (tag : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s : Joined α) (facts : IA64Tcg.Facts) (ctx : Context)
    (cfg : Before) (breakpoints : Breakpoints)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index)
    (sound : IA64Tcg.Sound s.data (IA64Alu.sdmRecord tag (slotBits low high index) ip index) facts)
    (entry : EntryFacts s (IA64Alu.sdmRecord tag (slotBits low high index) ip index)
      {ctx with stopAfter := templateAddStop (templateBits low) index})
    (aligned : ip &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0) :
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let slot := realSlot i.ri
    let issued := { s with control := setEntry s.control slot }
    let before := beforeFromBoundary cfg issued
    let c := {ctx with stopAfter := templateAddStop (templateBits low) index}
    IA64Slot.SDM.instructionDebug issued.control.psr = true →
    SDM.instructionDebugGate ip before.psr breakpoints = false →
    sourceAfterDebugReturn cfg breakpoints tag
      (IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index)) facts
      {ctx with stopAfter := cStop (templateBits low) index}
      (IA64Alu.sourceBundleStep tag low high ip index s facts ctx) =
      some (sdmBodyAfterDebug issued i
        (IA64Alu.sdmData tag s.data i (representedOperands s.data i)) c) := by
  intro i slot issued before c enabled noFault
  have checked := a1a5DebugRequested tag low high ip index s facts ctx encoding sound entry enabled
  have selected := (IA64Alu.decodeComplete tag low high ip index).2.mpr encoding
  have decoded := IA64Alu.decodedRecord_eq tag low high ip index selected
  have stopped := emittedStop_matches (templateBits low) index encoding.1
  have valid : slot.number.setWidth 32 < 3 := by cases slot <;> decide
  rw [checked, decoded, stopped]
  unfold sourceAfterDebugReturn
  change (if (cInstructionDebug before ⟨ip, slot.number.setWidth 32, 0⟩ breakpoints).isNone then
    some (sourceBodyAfterDebug issued i (IA64Alu.chosenData tag s.data i facts) c) else none) = _
  have returned : cInstructionDebug before ⟨ip, slot.number.setWidth 32, 0⟩ breakpoints = none := by
    rw [instructionDebugMatches before _ breakpoints aligned ivaAligned valid]
    simp [noFault]
  rw [returned]
  simp only [Option.isNone, if_true]
  rw [IA64Alu.chosenData_eq tag s.data i facts sound, IA64Alu.sdmData_represented]
  exact congrArg some (bodyAfterDebugMatches s i (IA64Tcg.sdStep s.data i (IA64Alu.operation tag)) c entry)

def dispatchReturnedAluIllegal (cfg : Before) (dst : IA64Tcg.Reg) :
    Option (Boundary α) → Option Observation
  | some (.fault stopped .illegal address raw) =>
    let before := beforeFromBoundary cfg stopped
    let request : IA64Slot.FaultRequest := ⟨cIntegerTargetFault dst, address, raw⟩
    (cDispatch before (cRaiseWithCode (request.code.setWidth 32) (fromSlotRequest request))).map
      (observe before)
  | _ => none

theorem a1a5DebugReturnIllegal (tag : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s : Joined α) (facts : IA64Tcg.Facts) (ctx : Context)
    (cfg : Before) (breakpoints : Breakpoints)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index)
    (sound : IA64Tcg.Sound s.data (IA64Alu.sdmRecord tag (slotBits low high index) ip index) facts)
    (entry : EntryFacts s (IA64Alu.sdmRecord tag (slotBits low high index) ip index)
      {ctx with stopAfter := templateAddStop (templateBits low) index})
    (aligned : ip &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0) :
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let slot := realSlot i.ri
    let issued := { s with control := setEntry s.control slot }
    let before := beforeFromBoundary cfg issued
    let stopped := expectedStopped s i ctx
    let faulted := beforeFromBoundary cfg stopped
    let decoded := IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index)
    IA64Slot.SDM.instructionDebug issued.control.psr = true →
    SDM.instructionDebugGate ip before.psr breakpoints = false →
    IA64Tcg.SDM.qualified s.data i.qp = true →
    IA64Tcg.SDM.legalTarget s.data i.dst = false →
    nativeOrdinary faulted →
    (SDM.collecting faulted.psr = true ∨ cfg.iva ≠ 0) →
    dispatchReturnedAluIllegal cfg decoded.dst
      (sourceAfterDebugReturn cfg breakpoints tag decoded facts
        {ctx with stopAfter := cStop (templateBits low) index}
        (IA64Alu.sourceBundleStep tag low high ip index s facts ctx)) =
      some (SDM.illegalEntry faulted ⟨ip, slot.number.setWidth 32, i.raw⟩) := by
  intro i slot issued before stopped faulted decoded enabled debugReturn qualified invalid native vector
  have continued :=
    a1a5DebugHelperReturns tag low high ip index s facts ctx cfg breakpoints
      encoding sound entry aligned ivaAligned enabled debugReturn
  change dispatchReturnedAluIllegal cfg decoded.dst _ = _
  rw [continued]
  have clean : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
  have prep : IA64Tcg.SDM.prepare s.data i = .fault .illegal := by
    simp [IA64Tcg.SDM.prepare, clean.1, clean.2.1, clean.2.2.1, clean.2.2.2, qualified, invalid]
  let c := {ctx with stopAfter := templateAddStop (templateBits low) index}
  have projected :
      sdmBodyAfterDebug issued i (IA64Alu.sdmData tag s.data i (representedOperands s.data i)) c =
        .fault stopped .illegal ⟨ip, slot.number⟩ i.raw := by
    unfold IA64Alu.sdmData
    rw [prep]
    rfl
  change dispatchReturnedAluIllegal cfg decoded.dst (some
    (sdmBodyAfterDebug issued i (IA64Alu.sdmData tag s.data i (representedOperands s.data i)) c)) = _
  rw [projected]
  let request : IA64Slot.FaultRequest := ⟨cIntegerTargetFault decoded.dst, ⟨ip, slot.number⟩, i.raw⟩
  change (cDispatch faulted
    (cRaiseWithCode (request.code.setWidth 32) (fromSlotRequest request))).map (observe faulted) = _
  have number : request.code = 2 := frame_fault_code _
  have valid : slot.number < 3 := by cases slot <;> decide
  rw [slot_request_enters faulted request number native aligned ivaAligned valid vector]
  rfl

theorem a1a5DebugReturnRetires (tag : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s : Joined α) (facts : IA64Tcg.Facts) (ctx : Context)
    (cfg : Before) (breakpoints : Breakpoints)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index)
    (sound : IA64Tcg.Sound s.data (IA64Alu.sdmRecord tag (slotBits low high index) ip index) facts)
    (entry : EntryFacts s (IA64Alu.sdmRecord tag (slotBits low high index) ip index)
      {ctx with stopAfter := templateAddStop (templateBits low) index})
    (aligned : ip &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0) :
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let slot := realSlot i.ri
    let issued := { s with control := setEntry s.control slot }
    let before := beforeFromBoundary cfg issued
    let qualified := IA64Tcg.SDM.qualified s.data i.qp
    IA64Slot.SDM.instructionDebug issued.control.psr = true →
    SDM.instructionDebugGate ip before.psr breakpoints = false →
    ctx.trackSuppression = false →
    ctx.trapDynamic = false →
    ctx.singleStepFlag = false →
    (if ctx.virtualAddress then ctx.vaImplemented else ctx.paImplemented) = true →
    (qualified = true → IA64Tcg.SDM.legalTarget s.data i.dst = true) →
    (qualified = true → IA64Tcg.SDM.definedSources s.data i (IA64Alu.operation tag)) →
    let data := if qualified then IA64Tcg.SDM.operate s.data i (IA64Alu.operation tag) else s.data
    let control := IA64Slot.SDM.restart
      {issued.control with lastSuccess := IA64Slot.SDM.success issued.control ip} ip slot false
    sourceAfterDebugReturn cfg breakpoints tag
      (IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index)) facts
      {ctx with stopAfter := cStop (templateBits low) index}
      (IA64Alu.sourceBundleStep tag low high ip index s facts ctx) =
      some (.retirement ⟨data, control⟩ qualified (templateAddStop (templateBits low) index)) := by
  intro i slot issued before qualified enabled noMatch suppress dynamic step implemented legal _
  have continued :=
    a1a5DebugHelperReturns tag low high ip index s facts ctx cfg breakpoints
      encoding sound entry aligned ivaAligned enabled noMatch
  rw [continued]
  let c := {ctx with stopAfter := templateAddStop (templateBits low) index}
  have clean : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
  have next : (c.trapDynamic || c.singleStepFlag ||
      !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = false := by
    change (ctx.trapDynamic || ctx.singleStepFlag ||
      !(if ctx.virtualAddress then ctx.vaImplemented else ctx.paImplemented)) = false
    simp [dynamic, step, implemented]
  have untracked : c.trackSuppression = false := suppress
  have dataCase : IA64Tcg.SDM.qualified s.data i.qp = qualified := rfl
  change some (sdmBodyAfterDebug issued i
    (IA64Alu.sdmData tag s.data i (representedOperands s.data i)) c) = _
  rw [IA64Alu.sdmData_represented]
  unfold IA64Tcg.sdStep IA64Tcg.SDM.prepare
  simp only [clean.1, clean.2.1, clean.2.2.1, clean.2.2.2, Bool.or_self, Bool.false_eq_true, if_false]
  rw [dataCase]
  cases taken : qualified
  · simp only [taken, Bool.not_false, if_true, IA64Tcg.finish, sdmBodyAfterDebug, referenceRetire,
      untracked, next, Bool.false_and, Bool.false_eq_true, if_false, savedAtEntry] <;> rfl
  · have target := legal taken
    simp only [taken, Bool.not_true, Bool.false_eq_true, if_false, if_true, target, Bool.or_self,
      IA64Tcg.finish, sdmBodyAfterDebug, referenceRetire, untracked, next, Bool.false_and,
      savedAtEntry] <;> rfl

end IA64ExceptionEntry
