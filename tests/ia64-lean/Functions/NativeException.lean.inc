/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionNative

open IA64Add FullDecodeSpec FullDecodeImplementation
open IA64ExceptionEntry

set_option maxRecDepth 16384
set_option maxHeartbeats 2000000

def psadFaultBefore (configuration : Before) (s : Joined α) (i : IA64Tcg.Slot)
    (ctx : Context) : Before :=
  let entered := savedAtEntry (setEntry s.control (realSlot i.ri)) ctx.trackSuppression
  { configuration with psr := entered.psr, lastSuccessfulBundle := entered.lastSuccess }

def psadIllegalObservation (s : Joined α) (i : IA64Tcg.Slot) (ctx : Context) (cfg : Before)
    (step : Boundary α) : Option IA64ExceptionEntry.Observation :=
  match step with
  | .fault _ .illegal address raw =>
    let before := psadFaultBefore cfg s i ctx
    let request : IA64Slot.FaultRequest := ⟨cIntegerTargetFault i.dst, address, raw⟩
    (cDispatch before (cRaiseWithCode (request.code.setWidth 32) (fromSlotRequest request))).map
      (observe before)
  | _ => none

theorem psadIllegalEnters (low high ip : FullDecodeSpec.Word) (index : BitVec 2)
    (s : Joined α) (facts : IA64Tcg.Facts) (ctx : Context) (cfg : Before)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      psadFormat low high index)
    (sound : IA64Tcg.Sound s.data (sdmPsadRecord low high ip index) facts)
    (defined : IA64Tcg.SDM.definedSources s.data (sdmPsadRecord low high ip index) psadInstruction)
    (entry : EntryFacts s (sdmPsadRecord low high ip index)
      {ctx with stopAfter := templateAddStop (templateBits low) index}) :
    let i := sdmPsadRecord low high ip index
    let before := psadFaultBefore cfg s i ctx
    IA64Slot.SDM.instructionDebug (setEntry s.control (realSlot i.ri)).psr = false →
    IA64Tcg.SDM.qualified s.data i.qp = true →
    IA64Tcg.SDM.legalTarget s.data i.dst = false →
    nativeOrdinary before → ip &&& 15 = 0 → cfg.iva &&& 0x7fff = 0 →
    (IA64ExceptionEntry.SDM.collecting before.psr = true ∨ before.iva ≠ 0) →
    psadIllegalObservation s i ctx cfg (sourcePsadSlot low high ip index s facts ctx) =
      some (IA64ExceptionEntry.SDM.illegalEntry before
        ⟨ip, (realSlot i.ri).number.setWidth 32, i.raw⟩) := by
  intro i before debug qp target ordinary alignedIp alignedIva legalMode
  have agree := (psadSlot_matches low high ip index s facts ctx encoding sound defined entry).2
  rw [agree]
  have ready : IA64Tcg.SDM.prepare s.data i = .fault .illegal := by
    have clean : i.malformed = false ∧ i.illegalPlacement = false ∧
        i.reservedField = false ∧ i.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    simp only [IA64Tcg.SDM.prepare, clean.1, clean.2.1, clean.2.2.1, clean.2.2.2,
      qp, target, Bool.not_true, Bool.not_false, Bool.false_eq_true, Bool.false_or, if_true,
      if_false]
  unfold sdmPsadSlot
  change psadIllegalObservation s i ctx cfg (referenceSlot s i (IA64Tcg.sdStep s.data i
    psadInstruction) {ctx with stopAfter := templateAddStop (templateBits low) index}) = _
  simp only [referenceSlot, debug, Bool.false_eq_true, if_false, IA64Tcg.sdStep,
    ready, IA64Tcg.finish, faultBoundary, psadIllegalObservation]
  let request : IA64Slot.FaultRequest :=
    ⟨cIntegerTargetFault i.dst, ⟨ip, (realSlot i.ri).number⟩, i.raw⟩
  have code : request.code = 2 := by simp [request, cIntegerTargetFault]
  have slot : request.address.slot < 3 := by
    change (realSlot i.ri).number < 3
    cases realSlot i.ri <;> decide
  change (cDispatch before (cRaiseWithCode (request.code.setWidth 32) (fromSlotRequest request))).map
    (observe before) = _
  rw [slot_request_enters before request code ordinary alignedIp alignedIva slot legalMode]
  rfl

end FunctionNative
