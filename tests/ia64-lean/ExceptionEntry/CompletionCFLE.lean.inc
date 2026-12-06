/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

-- SDM Vol. 2 §5.3 step 4 and Table 8-2 note c (Single Step and UI).
theorem completionIsrCapturesCFLE (before : Before) (bundle : Word)
    (slot : IA64Slot.Slot) :
    let status := SDM.illegalIsr (slot.number.setWidth 2)
      (!SDM.collecting before.psr || before.icInFlight)
    ((status ||| 8).getLsbD 38 = false) ∧
    ((status ||| SDM.uiCode before.psr).getLsbD 38 = false) ∧
    ((SDM.singleStepEntry before bundle slot).isr.getLsbD 38 = before.cfle) ∧
    ((SDM.unimplementedEntry before bundle slot).isr.getLsbD 38 = before.cfle) := by
  simp only [SDM.singleStepEntry, SDM.unimplementedEntry, SDM.illegalIsr, SDM.uiCode]
  generalize slot.number.setWidth 2 = index
  generalize (!SDM.collecting before.psr || before.icInFlight) = nested
  generalize before.psr.getLsbD 40 = singleStep
  generalize before.cfle = cfle
  bv_decide

theorem cCompletionIsrOmitsCFLE (live : Before) (packet : Pending)
    (lowSyndrome : live.isr.getLsbD 38 = false) :
    (cStepVector live packet).isr.getLsbD 38 = false ∧
    (cUiVector live packet).isr.getLsbD 38 = false := by
  simp only [cUiVector, cStepVector, observe, cIsr]
  generalize live.isr = syndrome at *
  generalize packet.faultSlot.setWidth 8 = slot
  generalize cCollect live.psr = collect
  generalize live.icInFlight = inFlight
  bv_decide

set_option maxHeartbeats 1000000 in
theorem sequentialCompletionCFLE (cfg : Before) (completed : IA64Add.Joined α) (executed : Bool)
    (bundle : Word) (slot : IA64Slot.Slot) (va pa : Bool)
    (native : nativeOrdinary (beforeFromBoundary cfg completed)) (aligned : bundle &&& 15 = 0) :
    let before := beforeFromBoundary cfg completed
    let packet := IA64Slot.SDM.trapPayload completed.control bundle slot false
    let source := IA64Add.Boundary.native completed executed packet
    let callIR := fun (r : IA64Tcg.State α × Bool × Observation) => r.2.2.isr.getLsbD 38
    let implemented := if completed.control.psr.getLsbD 36 then va else pa
    (implemented = true → completed.control.psr.getLsbD 40 = true →
      ((sequentialStepObservation cfg source va pa).map callIR =
        some ((SDM.singleStepEntry before bundle slot).isr.getLsbD 38) ↔ cfg.cfle = false)) ∧
    (implemented = false →
      ((sequentialUiObservation cfg source va pa).map callIR =
        some ((SDM.unimplementedEntry before bundle slot).isr.getLsbD 38) ↔ cfg.cfle = false)) := by
  intro before packet source callIR implemented
  obtain ⟨_, _, stepIR, uiIR⟩ := completionIsrCapturesCFLE before bundle slot
  have incoming : before.cfle = cfg.cfle := rfl
  refine ⟨?_, ?_⟩
  · intro address step
    unfold sequentialStepObservation
    change ((cCompletion before packet va pa).bind _).map callIR = _ ↔ _
    rw [sequential_single_step before completed.control bundle slot va pa step address aligned]
    dsimp only [Option.bind]
    rw [if_pos ⟨rfl, native.1, native.2.1⟩]
    have clear : (8 : Word).getLsbD 38 = false := by decide
    let next := IA64Slot.SDM.successor bundle slot false
    let live := { before with
      psr := SDM.withRestartSlot before.psr (next.slot.setWidth 2)
      isr := 8
      lastSuccessfulBundle := SDM.stepHistory completed.control.psr before.lastSuccessfulBundle bundle
      nativeCompletionTrap := true }
    let pending : Pending := ⟨next.bundle, next.bundle, bundle, slot.number.setWidth 32, 38, 38, 38⟩
    have observed := (cCompletionIsrOmitsCFLE live pending clear).1
    change some ((cStepVector live pending).isr.getLsbD 38) = _ ↔ _
    rw [observed, stepIR, incoming, Option.some.injEq]
    exact eq_comm
  · intro address
    unfold sequentialUiObservation
    change ((cCompletion before packet va pa).bind _).map callIR = _ ↔ _
    rw [sequentialUiPacket before completed.control bundle slot va pa address aligned]
    dsimp only [Option.bind]
    rw [if_pos ⟨by rw [raise_packet_with_code], native.1, native.2.1⟩]
    have clear : (SDM.uiCode completed.control.psr).getLsbD 38 = false := by
      unfold SDM.uiCode
      generalize completed.control.psr.getLsbD 40 = ss
      bv_decide
    let next := IA64Slot.SDM.successor bundle slot false
    let live := { before with
      psr := SDM.withRestartSlot before.psr (next.slot.setWidth 2)
      isr := SDM.uiCode completed.control.psr
      lastSuccessfulBundle := SDM.stepHistory completed.control.psr before.lastSuccessfulBundle bundle
      nativeCompletionTrap := true }
    let pending := cRaiseWithCode cUiNumber ⟨next.bundle, slot.number.setWidth 32, bundle⟩
    have observed := (cCompletionIsrOmitsCFLE live pending clear).2
    change some ((cUiVector live pending).isr.getLsbD 38) = _ ↔ _
    rw [observed, uiIR, incoming, Option.some.injEq]
    exact eq_comm

end IA64ExceptionEntry
