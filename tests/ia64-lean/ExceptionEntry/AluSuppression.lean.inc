/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Add IA64Suppression
open FullDecodeSpec FullDecodeImplementation

structure SuppressionResume (α : Type) where
  next : Joined α
  executed : Bool
  groupStart : Bool
  flushRequested : Bool
  inFlight : Bool
  irqDeferred : Bool
  lookup : Bool

def injectCleared (s : Joined α) (r : SuppressionResult) : Joined α :=
  { s with control := { s.control with psr := r.state.psr, savedSuppression := r.state.snapshot } }

def savedSuppressionInput (s : Joined α) (cfg : Before) (deferred : Bool) : SuppressionState :=
  ⟨s.control.psr, s.control.savedSuppression, cfg.icInFlight, deferred⟩

def sourceSuppressionResume (cfg : Before) (deferred : Bool) (c : Context)
    (bundle : Word) (slot : IA64Slot.Slot) (boundary : Boundary α) : Option (SuppressionResume α) :=
  match boundary with
  | .suppression completed executed =>
    let result := cClear (savedSuppressionInput completed cfg deferred)
    let live := injectCleared completed result
    let request := (IA64Slot.emitNative live.control false c.trapDynamic c.singleStepFlag
      c.virtualAddress c.vaImplemented c.paImplemented bundle slot false).run live.control
    let finish :=
      let controls := ((IA64Slot.emitAdvance (some slot.number) bundle slot false).run live.control).1
      some ⟨{ live with control := controls }, executed, c.stopAfter, result.needsFlush,
        result.state.inFlight, result.state.deferred, c.trackSuppression⟩
    match request.2 with
    | .native call :: _ =>
      if (cCompletion (beforeFromBoundary cfg live) call c.vaImplemented c.paImplemented).isNone then
        finish
      else none
    | _ => finish
  | _ => none

def sdmSuppressionResume (cfg : Before) (deferred : Bool) (c : Context)
    (bundle : Word) (slot : IA64Slot.Slot) (completed : Joined α) (executed : Bool) :
    SuppressionResume α :=
  let result := clearSuppression (savedSuppressionInput completed cfg deferred)
  let live := injectCleared completed result
  ⟨{ live with control := IA64Slot.SDM.restart live.control bundle slot false },
    executed, c.stopAfter, result.needsFlush, result.state.inFlight, result.state.deferred, true⟩

private theorem clearPreservesRi (control : IA64Slot.State) (inFlight deferred : Bool) :
    IA64Slot.SDM.ri (clearSuppression ⟨control.psr, control.savedSuppression, inFlight, deferred⟩).state.psr =
      IA64Slot.SDM.ri control.psr := by
  simp only [clearSuppression, IA64Slot.SDM.ri, suppressionMask]
  generalize control.psr = psr
  generalize control.savedSuppression = snapshot
  bv_decide

theorem suppressionResume_noTrap (cfg : Before) (deferred : Bool) (c : Context)
    (bundle : Word) (slot : IA64Slot.Slot) (completed : Joined α) (executed : Bool)
    (tracking : c.trackSuppression = true) (address : completed.control.ip = bundle)
    (ri : IA64Slot.SDM.ri completed.control.psr = slot.number)
    (implemented :
      let cleared := clearSuppression (savedSuppressionInput completed cfg deferred)
      (if cleared.state.psr.getLsbD 36 then c.vaImplemented else c.paImplemented) = true)
    (stepOff : (clearSuppression (savedSuppressionInput completed cfg deferred)).state.psr.getLsbD 40 = false) :
    sourceSuppressionResume cfg deferred c bundle slot (.suppression completed executed) =
      some (sdmSuppressionResume cfg deferred c bundle slot completed executed) := by
  let cleared := clearSuppression (savedSuppressionInput completed cfg deferred)
  let live := injectCleared completed cleared
  have seenRi : IA64Slot.RISound live.control (some slot.number) := by
    intro n selected
    exact (clearPreservesRi completed.control cfg.icInFlight deferred).trans
      (ri.trans (Option.some.inj selected))
  have advanced := IA64Slot.emittedAdvance live.control (some slot.number) bundle slot false seenRi address
  have emitted := IA64Slot.emittedNative live.control live.control
    false c.trapDynamic c.singleStepFlag c.virtualAddress c.vaImplemented c.paImplemented bundle slot false rfl
  have noTrap := sequentialNoTrapPacket (beforeFromBoundary cfg live) live.control bundle slot
    c.vaImplemented c.paImplemented implemented stepOff
  unfold sourceSuppressionResume sdmSuppressionResume
  simp only [clearMatches, tracking]
  change (match ((IA64Slot.emitNative live.control false c.trapDynamic c.singleStepFlag
    c.virtualAddress c.vaImplemented c.paImplemented bundle slot false).run live.control).2 with
    | IA64Slot.Event.native request :: _ =>
      if (cCompletion (beforeFromBoundary cfg live) request c.vaImplemented c.paImplemented).isNone then
        some (SuppressionResume.mk
          { live with control := ((IA64Slot.emitAdvance (some slot.number) bundle slot false).run live.control).1 }
          executed c.stopAfter cleared.needsFlush cleared.state.inFlight cleared.state.deferred true)
      else none
    | _ => some (SuppressionResume.mk
        { live with control := ((IA64Slot.emitAdvance (some slot.number) bundle slot false).run live.control).1 }
        executed c.stopAfter cleared.needsFlush cleared.state.inFlight cleared.state.deferred true)) = _
  rw [emitted, advanced]
  by_cases needed : (c.trapDynamic || c.singleStepFlag ||
      !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = true
  · simp only [if_pos needed, Prod.snd, noTrap, Option.isNone, if_true]
    rfl
  · simp only [if_neg needed, Prod.snd]
    rfl

theorem a1a5SuppressionReturns (tag : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s completed : Joined α) (facts : IA64Tcg.Facts)
    (ctx : Context) (cfg : Before) (deferred executed : Bool)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index)
    (sound : IA64Tcg.Sound s.data (IA64Alu.sdmRecord tag (slotBits low high index) ip index) facts)
    (entry : EntryFacts s (IA64Alu.sdmRecord tag (slotBits low high index) ip index)
      {ctx with stopAfter := templateAddStop (templateBits low) index})
    (issued : IA64Alu.sourceBundleStep tag low high ip index s facts ctx =
      .suppression completed executed)
    (tracking : ctx.trackSuppression = true) (address : completed.control.ip = ip)
    (ri : IA64Slot.SDM.ri completed.control.psr =
      (realSlot (IA64Alu.sdmRecord tag (slotBits low high index) ip index).ri).number)
    (implemented :
      let cleared := clearSuppression (savedSuppressionInput completed cfg deferred)
      (if cleared.state.psr.getLsbD 36 then ctx.vaImplemented else ctx.paImplemented) = true)
    (stepOff : (clearSuppression (savedSuppressionInput completed cfg deferred)).state.psr.getLsbD 40 = false) :
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let slot := realSlot i.ri
    let c := { ctx with stopAfter := templateAddStop (templateBits low) index }
    (∃ inputs, OperandChoice s.data i inputs ∧
      IA64Alu.sdmBundleStep tag low high ip index s inputs ctx = .suppression completed executed) ∧
    sourceSuppressionResume cfg deferred c ip slot
      (IA64Alu.sourceBundleStep tag low high ip index s facts ctx) =
        some (sdmSuppressionResume cfg deferred c ip slot completed executed) := by
  intro i slot c
  obtain ⟨_, operands, chosen, related⟩ :=
    IA64Alu.sdmBundleRefines tag low high ip index s facts ctx encoding sound entry
  refine ⟨⟨operands, chosen, related.symm.trans issued⟩, ?_⟩
  rw [issued]
  exact suppressionResume_noTrap cfg deferred c ip slot completed executed tracking address ri
    implemented stepOff

end IA64ExceptionEntry
