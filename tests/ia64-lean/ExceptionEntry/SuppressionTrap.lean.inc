/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Add IA64Suppression FullDecodeSpec FullDecodeImplementation

private def withFlush (flush : Bool) (observation : IA64Tcg.State α × Bool × Observation) :
    IA64Tcg.State α × Bool × Observation × Bool :=
  (observation.1, observation.2.1, observation.2.2, flush)

def sourceSuppressionTrap (cfg : Before) (deferred : Bool) (c : Context)
    (bundle : Word) (slot : IA64Slot.Slot) (boundary : Boundary α) :
    Option (IA64Tcg.State α × Bool × Observation × Bool) :=
  match boundary with
  | .suppression completed executed =>
    let cleared := cClear (savedSuppressionInput completed cfg deferred)
    let live := injectCleared completed cleared
    let events := ((IA64Slot.emitNative live.control false c.trapDynamic c.singleStepFlag
      c.virtualAddress c.vaImplemented c.paImplemented bundle slot false).run live.control).2
    match events with
    | .native request :: _ =>
      let packet := Boundary.native live executed request
      let ui := sequentialUiObservation cfg packet c.vaImplemented c.paImplemented
      let trap := ui.orElse fun _ => sequentialStepObservation cfg packet c.vaImplemented c.paImplemented
      trap.map (withFlush cleared.needsFlush)
    | _ => none
  | _ => none

theorem suppressionTrapDelivers (cfg : Before) (deferred : Bool) (c : Context)
    (bundle : Word) (slot : IA64Slot.Slot) (completed : Joined α) (executed : Bool)
    (needed : (c.trapDynamic || c.singleStepFlag ||
      !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = true)
    (bundleAligned : bundle &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0)
    (frame : cfg.cfle = false) :
    let cleared := clearSuppression (savedSuppressionInput completed cfg deferred)
    let live := injectCleared completed cleared
    let before := beforeFromBoundary cfg live
    let implemented := if live.control.psr.getLsbD 36 then c.vaImplemented else c.paImplemented
    nativeOrdinary before →
    (implemented = false ∨ live.control.psr.getLsbD 40 = true) →
    sourceSuppressionTrap cfg deferred c bundle slot (.suppression completed executed) =
      some (completed.data, executed,
        if implemented then SDM.singleStepEntry before bundle slot
        else SDM.unimplementedEntry before bundle slot, cleared.needsFlush) := by
  intro cleared live before implemented native effective
  have emitted := IA64Slot.emittedNative live.control live.control
    false c.trapDynamic c.singleStepFlag c.virtualAddress c.vaImplemented c.paImplemented bundle slot false rfl
  unfold sourceSuppressionTrap
  simp only [clearMatches]
  change (match ((IA64Slot.emitNative live.control false c.trapDynamic c.singleStepFlag
    c.virtualAddress c.vaImplemented c.paImplemented bundle slot false).run live.control).2 with
    | IA64Slot.Event.native request :: _ =>
      ((sequentialUiObservation cfg (.native live executed request) c.vaImplemented c.paImplemented).orElse
        fun _ => sequentialStepObservation cfg (.native live executed request) c.vaImplemented c.paImplemented).map
        (withFlush cleared.needsFlush)
    | _ => none) = _
  rw [emitted]
  simp only [needed, if_true, Prod.snd]
  cases status : implemented with
  | false =>
    rw [sequentialUiObserved cfg live executed bundle slot c.vaImplemented c.paImplemented
      status native bundleAligned ivaAligned frame]
    rfl
  | true =>
    have step : live.control.psr.getLsbD 40 = true := effective.resolve_left (by simp [status])
    have uiNone : sequentialUiObservation cfg
        (.native live executed (IA64Slot.SDM.trapPayload live.control bundle slot false))
        c.vaImplemented c.paImplemented = none := by
      dsimp only [sequentialUiObservation]
      rw [sequential_single_step _ _ _ _ _ _ step status bundleAligned]
      simp [raise_packet_with_code, cSingleStepNumber, cUiNumber]
    rw [uiNone]
    simp only [Option.orElse]
    rw [sequential_step_observed cfg live executed bundle slot c.vaImplemented c.paImplemented
      step status native bundleAligned ivaAligned frame]
    rfl

theorem a1a5SuppressionTrap (tag : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s completed : Joined α) (facts : IA64Tcg.Facts)
    (ctx : Context) (cfg : Before) (deferred executed : Bool)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index)
    (sound : IA64Tcg.Sound s.data (IA64Alu.sdmRecord tag (slotBits low high index) ip index) facts)
    (entry : EntryFacts s (IA64Alu.sdmRecord tag (slotBits low high index) ip index)
      {ctx with stopAfter := templateAddStop (templateBits low) index})
    (issued : IA64Alu.sourceBundleStep tag low high ip index s facts ctx = .suppression completed executed)
    (needed : (ctx.trapDynamic || ctx.singleStepFlag ||
      !(if ctx.virtualAddress then ctx.vaImplemented else ctx.paImplemented)) = true)
    (bundleAligned : ip &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0)
    (frame : cfg.cfle = false) :
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let slot := realSlot i.ri
    let c := {ctx with stopAfter := templateAddStop (templateBits low) index}
    let cleared := clearSuppression (savedSuppressionInput completed cfg deferred)
    let live := injectCleared completed cleared
    let before := beforeFromBoundary cfg live
    let implemented := if live.control.psr.getLsbD 36 then c.vaImplemented else c.paImplemented
    nativeOrdinary before →
    (implemented = false ∨ live.control.psr.getLsbD 40 = true) →
    (∃ inputs, OperandChoice s.data i inputs ∧
      IA64Alu.sdmBundleStep tag low high ip index s inputs ctx = .suppression completed executed) ∧
    sourceSuppressionTrap cfg deferred c ip slot
      (IA64Alu.sourceBundleStep tag low high ip index s facts ctx) =
      some (completed.data, executed,
        if implemented then SDM.singleStepEntry before ip slot
        else SDM.unimplementedEntry before ip slot, cleared.needsFlush) := by
  intro i slot c cleared live before implemented native effective
  obtain ⟨_, operands, chosen, related⟩ :=
    IA64Alu.sdmBundleRefines tag low high ip index s facts ctx encoding sound entry
  refine ⟨⟨operands, chosen, related.symm.trans issued⟩, ?_⟩
  rw [issued]
  exact suppressionTrapDelivers cfg deferred c ip slot completed executed needed bundleAligned
    ivaAligned frame native effective

end IA64ExceptionEntry
