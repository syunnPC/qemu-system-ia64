/- SPDX-License-Identifier: GPL-2.0-or-later -/

open IA64Slot (NativeRequest emitRI emitDebug emitSuccess emitNative emitAdvance)
open IA64Add (realSlot)
open IA64ExceptionEntry (Before Pending Breakpoints cInstructionDebug cCompletion)
open IA64Suppression (SuppressionState SuppressionResult cClear clearSuppression)

structure M50Completion where
  exceptionConfig : Before
  breakpoints : Breakpoints
  interruptDeferred : Bool

-- The data projection includes all registers and memory unaffected by
-- the body. Control, TLB flush requests, and interruption delivery are
-- observed separately. A completion packet precedes trap delivery.
inductive M50End (α : Type) where
  | debug (data : IA64Tcg.State α) (result : IA64ExceptionEntry.Observation × Option Word)
  | trap (data : IA64Tcg.State α) (executed : Bool) (packet : Before × Pending)
      (flushRequested : Bool)
  | retired (data : IA64Tcg.State α) (control : IA64Slot.State)
      (executed stopAfter lookup flushRequested interruptDeferred : Bool)

def M50End.data : M50End α → IA64Tcg.State α
  | .debug data _ | .trap data _ _ _ | .retired data _ _ _ _ _ _ => data

def m50Before (cfg : M50Completion) (control : IA64Slot.State) : Before :=
  { cfg.exceptionConfig with psr := control.psr, lastSuccessfulBundle := control.lastSuccess }

def m50Suppression (cfg : M50Completion) (control : IA64Slot.State) : SuppressionState :=
  ⟨control.psr, control.savedSuppression, cfg.exceptionConfig.icInFlight, cfg.interruptDeferred⟩

def m50Uncleared (state : SuppressionState) : SuppressionResult := ⟨state, false, false, false⟩

def m50Live (control : IA64Slot.State) (result : SuppressionResult) : IA64Slot.State :=
  { control with psr := result.state.psr, savedSuppression := result.state.snapshot }

def cM50ExitControl (control : IA64Slot.State) (c : Context) : IA64Slot.State :=
  if c.trackSuppression then ((IA64Slot.emitGroupAtExit c.stopAfter).run control).1 else control

def m50ExitControl (control : IA64Slot.State) (c : Context) : IA64Slot.State :=
  if c.trackSuppression then { control with groupStart := c.stopAfter } else control

private theorem m50ExitControl_matches (control : IA64Slot.State) (c : Context) :
    cM50ExitControl control c = m50ExitControl control c := by
  simp [cM50ExitControl, m50ExitControl, IA64Slot.emittedGroup]

def cM50Finish (cfg : M50Completion) (s : Joined α) (i : IA64Tcg.Slot)
    (facts : IA64Tcg.Facts) (c : Context) : M50End α :=
  let slot := realSlot i.ri
  let entered := ((emitRI c.knownRI slot.number).run s.control).1
  let address : IA64Slot.Address := ⟨i.ip, slot.number⟩
  let debug := (emitDebug c.debugDynamic c.debugFlag address).run entered
  let debugResult := if IA64Slot.Event.debug address ∈ debug.2 then
      cInstructionDebug (m50Before cfg entered) ⟨i.ip, slot.number.setWidth 32, 0⟩ cfg.breakpoints
    else none
  match debugResult with
  | some observed => .debug s.data observed
  | none =>
    let executed := IA64Tcg.sourcePredicate s.data i facts
    let issued := IA64Add.captureSuppression entered c.trackSuppression
    let noted := (emitSuccess c.knownIC c.record c.trackSuppression i.ip).run issued
    let input := m50Suppression cfg noted.1
    let cleared := if IA64Slot.Event.clearSuppression ∈ noted.2 then cClear input else m50Uncleared input
    let live := m50Live noted.1 cleared
    let checks := (emitNative live false c.trapDynamic c.singleStepFlag c.virtualAddress
        c.vaImplemented c.paImplemented i.ip slot false).run live
    let trap := match checks.2 with
      | .native call :: _ => cCompletion (m50Before cfg live) call c.vaImplemented c.paImplemented
      | _ => none
    match trap with
    | some packet => .trap s.data executed packet cleared.needsFlush
    | none =>
      let next := ((emitAdvance (some slot.number) i.ip slot false).run live).1
      .retired s.data (cM50ExitControl next c) executed c.stopAfter c.trackSuppression cleared.needsFlush cleared.state.deferred

theorem cM50Finish_preserves (cfg : M50Completion) (s : Joined α) (i : IA64Tcg.Slot)
    (facts : IA64Tcg.Facts) (c : Context) : (cM50Finish cfg s i facts c).data = s.data := by
  simp only [cM50Finish]
  split
  · rfl
  · split <;> rfl

-- Vol. 2 §5.3 completion after a fault-free instruction. Once the debug
-- check returns, no-op and nullification consume the same suppression
-- state and move to the same restart point.
def m50Noted (s : IA64Slot.State) (i : IA64Tcg.Slot) (track : Bool) : IA64Slot.State :=
  let entered := IA64Add.setEntry s (realSlot i.ri)
  let issued := IA64Add.savedAtEntry entered track
  { issued with lastSuccess := IA64Slot.SDM.success issued i.ip }

def m50Cleared (cfg : M50Completion) (noted : IA64Slot.State) (track : Bool) : SuppressionResult :=
  let state := m50Suppression cfg noted
  if track && state.snapshot != 0 then clearSuppression state else m50Uncleared state

def m50Implemented (control : IA64Slot.State) (c : Context) : Bool :=
  if control.psr.getLsbD 36 then c.vaImplemented else c.paImplemented

def m50ReferenceRetirement (cfg : M50Completion) (s : Joined α) (i : IA64Tcg.Slot)
    (c : Context) : M50End α :=
  let noted := m50Noted s.control i c.trackSuppression
  let cleared := m50Cleared cfg noted c.trackSuppression
  let live := m50Live noted cleared
  .retired s.data (m50ExitControl (IA64Slot.SDM.restart live i.ip (realSlot i.ri) false) c)
    (IA64Tcg.SDM.qualified s.data i.qp) c.stopAfter c.trackSuppression
    cleared.needsFlush cleared.state.deferred

private theorem m50CompletionReturns (cfg : M50Completion) (control : IA64Slot.State)
    (bundle : Word) (slot : IA64Slot.Slot) (c : Context)
    (implemented : m50Implemented control c = true) (notStepping : control.psr.getLsbD 40 = false) :
    cCompletion (m50Before cfg control) (IA64Slot.SDM.trapPayload control bundle slot false)
      c.vaImplemented c.paImplemented = none := by
  have mode : (control.psr &&& 68719476736#64 = 0) =
      (control.psr.getLsbD 36 = false) := by
    generalize control.psr = psr
    bv_decide
  have ss : control.psr &&& 1099511627776#64 = 0 := by
    generalize control.psr = psr at *
    bv_decide
  have target : (if control.psr &&& 68719476736#64 = 0 then c.paImplemented
      else c.vaImplemented) = true := by
    by_cases physical : control.psr &&& 68719476736#64 = 0
    · have it := Eq.mp mode physical
      simpa only [physical, if_true] using
        (show c.paImplemented = true by simpa only [m50Implemented, it, if_false, Bool.false_eq_true] using implemented)
    · have it : control.psr.getLsbD 36 = true := by
        cases h : control.psr.getLsbD 36 with
        | false => exact False.elim (physical (Eq.mpr mode h))
        | true => rfl
      simpa only [physical, if_false] using
        (show c.vaImplemented = true by simpa only [m50Implemented, it, if_true] using implemented)
  by_cases physical : control.psr &&& 68719476736#64 = 0 <;>
    simp [cCompletion, IA64Slot.SDM.trapPayload, physical, ss] at * <;> assumption

private theorem m50LiveAt (cfg : M50Completion) (s : Joined α) (i : IA64Tcg.Slot) (c : Context)
    (facts : EntryFacts s i c) :
    let noted := m50Noted s.control i c.trackSuppression
    let live := m50Live noted (m50Cleared cfg noted c.trackSuppression)
    live.ip = i.ip ∧ IA64Slot.SDM.ri live.psr = (realSlot i.ri).number := by
  let entered := IA64Add.setEntry s.control (realSlot i.ri)
  have ri := IA64Add.psrInstalledRI s.control (realSlot i.ri)
  have cleared (psr snapshot : Word) :
      IA64Slot.SDM.ri (psr &&& ~~~(snapshot &&& IA64Suppression.suppressionMask)) =
        IA64Slot.SDM.ri psr := by
    simp only [IA64Slot.SDM.ri, IA64Suppression.suppressionMask]
    bv_decide
  refine ⟨?_, ?_⟩
  · cases h : c.trackSuppression <;>
      simpa [m50Live, m50Noted, IA64Add.savedAtEntry, IA64Add.setEntry, h] using facts.atIp
  · simp only [m50Live, m50Cleared]
    split
    · simp only [clearSuppression, m50Suppression, cleared, m50Noted]
      cases h : c.trackSuppression <;> simpa [IA64Add.savedAtEntry, h] using ri
    · simp only [m50Uncleared, m50Suppression, m50Noted]
      cases h : c.trackSuppression <;> simpa [IA64Add.savedAtEntry, h] using ri

private theorem m50RetirementTail (cfg : M50Completion) (s : Joined α)
    (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts) (c : Context)
    (sound : IA64Tcg.Sound s.data i facts) (entry : EntryFacts s i c)
    (debugReturn : IA64ExceptionEntry.SDM.instructionDebugGate i.ip
      (IA64Add.setEntry s.control (realSlot i.ri)).psr cfg.breakpoints = false)
    (ordinary : let noted := m50Noted s.control i c.trackSuppression
      let live := m50Live noted (m50Cleared cfg noted c.trackSuppression)
      m50Implemented live c = true ∧ live.psr.getLsbD 40 = false) :
    cM50Finish cfg s i facts c = m50ReferenceRetirement cfg s i c := by
  let slot := realSlot i.ri
  let entered := IA64Add.setEntry s.control slot
  let issued := IA64Add.savedAtEntry entered c.trackSuppression
  let noted := m50Noted s.control i c.trackSuppression
  let cleared := m50Cleared cfg noted c.trackSuppression
  let live := m50Live noted cleared
  have setRi := IA64Slot.emittedRI s.control c.knownRI slot.number entry.ri (IA64Add.slotIndexBound slot)
  have debug := IA64Slot.emittedDebug entered c.debugDynamic c.debugFlag
    ⟨i.ip, slot.number⟩ entry.debug
  have debugNoFault :
      cInstructionDebug (m50Before cfg entered) ⟨i.ip, slot.number.setWidth 32, 0⟩ cfg.breakpoints = none := by
    simp [cInstructionDebug, IA64ExceptionEntry.debugGateMatches, m50Before, debugReturn, entered, slot]
  have collect : ∀ v, c.knownIC = some v → IA64Slot.SDM.collecting issued.psr = v := by
    cases h : c.trackSuppression <;> simpa [issued, entered, IA64Add.savedAtEntry, h] using entry.collecting
  have share : c.record = false → IA64Slot.SDM.collecting issued.psr = true →
      issued.lastSuccess = i.ip &&& ~~~15#64 := by
    cases h : c.trackSuppression <;> simpa [issued, entered, IA64Add.savedAtEntry, h] using entry.shared
  have history := IA64Slot.emittedSuccess issued c.knownIC c.record c.trackSuppression i.ip collect share
  have ⟨ip, ri⟩ := m50LiveAt cfg s i c entry
  have riSound : IA64Slot.RISound live (some slot.number) := by
    intro n selected
    exact ri.trans (Option.some.inj selected)
  have advance := IA64Slot.emittedAdvance live (some slot.number) i.ip slot false riSound ip
  have checks := IA64Slot.emittedNative live live false c.trapDynamic c.singleStepFlag
    c.virtualAddress c.vaImplemented c.paImplemented i.ip slot false rfl
  have noTrap := m50CompletionReturns cfg live i.ip slot c ordinary.1 ordinary.2
  have enter : (emitRI c.knownRI (realSlot i.ri).number).run s.control = (entered, []) := setRi
  have notDebug :
      (if IA64Slot.Event.debug ⟨i.ip, slot.number⟩ ∈
          ((emitDebug c.debugDynamic c.debugFlag ⟨i.ip, slot.number⟩).run entered).2 then
        cInstructionDebug (m50Before cfg entered) ⟨i.ip, slot.number.setWidth 32, 0⟩ cfg.breakpoints
      else none) = none := by rw [debugNoFault]; split <;> rfl
  simp only [cM50Finish, enter, Prod.fst]
  rw [notDebug]
  simp only [IA64Add.captureSuppression_eq, IA64Tcg.sourcePredicate_eq _ _ _ sound]
  have success : { issued with lastSuccess := IA64Slot.SDM.success issued i.ip } = noted := rfl
  rw [history, success]
  have clearEq :
      (if IA64Slot.Event.clearSuppression ∈
          (if c.trackSuppression && issued.savedSuppression != 0 then [IA64Slot.Event.clearSuppression] else [])
        then cClear (m50Suppression cfg noted) else m50Uncleared (m50Suppression cfg noted)) = cleared := by
    change _ = (if c.trackSuppression && issued.savedSuppression != 0
      then clearSuppression (m50Suppression cfg noted) else m50Uncleared (m50Suppression cfg noted))
    by_cases tracking : (c.trackSuppression && issued.savedSuppression != 0) = true <;>
      simp [tracking, IA64Suppression.clearMatches]
  simp only [Prod.fst, Prod.snd, clearEq]
  change (match (match ((emitNative live false c.trapDynamic c.singleStepFlag c.virtualAddress
        c.vaImplemented c.paImplemented i.ip slot false).run live).2 with
      | .native call :: _ => cCompletion (m50Before cfg live) call c.vaImplemented c.paImplemented
      | _ => none) with
    | some packet => M50End.trap s.data (IA64Tcg.SDM.qualified s.data i.qp) packet cleared.needsFlush
    | none => M50End.retired s.data (cM50ExitControl
      ((emitAdvance (some slot.number) i.ip slot false).run live).1 c)
      (IA64Tcg.SDM.qualified s.data i.qp) c.stopAfter c.trackSuppression cleared.needsFlush cleared.state.deferred) = _
  rw [checks, advance, m50ExitControl_matches]
  by_cases needed : (c.trapDynamic || c.singleStepFlag ||
      !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = true
  · simp only [if_pos needed, Prod.snd, Prod.fst, noTrap]
    rfl
  · simp only [if_neg needed, Prod.snd, Prod.fst]
    rfl

private theorem m50DebugTaken (cfg : M50Completion) (s : Joined α)
    (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts) (c : Context) (entry : EntryFacts s i c)
    (aligned : i.ip &&& 15 = 0) (ivaAligned : cfg.exceptionConfig.iva &&& 0x7fff = 0)
    (taken : IA64ExceptionEntry.SDM.instructionDebugGate i.ip
      (IA64Add.setEntry s.control (realSlot i.ri)).psr cfg.breakpoints = true) :
    let slot := realSlot i.ri
    let before := m50Before cfg (IA64Add.setEntry s.control slot)
    cM50Finish cfg s i facts c =
      .debug s.data (IA64ExceptionEntry.SDM.instructionDebugEntry
        before ⟨i.ip, slot.number.setWidth 32, 0⟩) := by
  let slot := realSlot i.ri
  let entered := IA64Add.setEntry s.control slot
  have enter : (emitRI c.knownRI (realSlot i.ri).number).run s.control = (entered, []) :=
    IA64Slot.emittedRI s.control c.knownRI slot.number entry.ri (IA64Add.slotIndexBound slot)
  have debug := IA64Slot.emittedDebug entered c.debugDynamic c.debugFlag
    ⟨i.ip, slot.number⟩ entry.debug
  have enabled : IA64Slot.SDM.instructionDebug entered.psr = true := by
    have gate := taken
    change IA64ExceptionEntry.SDM.instructionDebugGate i.ip entered.psr cfg.breakpoints = true at gate
    simp only [IA64ExceptionEntry.SDM.instructionDebugGate, Bool.and_eq_true] at gate
    have mask : ∀ psr : BitVec 64,
        psr.getLsbD 24 = true → IA64Slot.SDM.instructionDebug psr = true := by
      intro psr active
      unfold IA64Slot.SDM.instructionDebug
      bv_decide
    exact mask entered.psr gate.1.1
  have valid : slot.number.setWidth 32 < 3 := by cases slot <;> decide
  have helper := IA64ExceptionEntry.instructionDebugMatches (m50Before cfg entered)
    ⟨i.ip, slot.number.setWidth 32, 0⟩ cfg.breakpoints aligned ivaAligned valid
  change IA64ExceptionEntry.SDM.instructionDebugGate i.ip (m50Before cfg entered).psr
    cfg.breakpoints = true at taken
  simp only [taken, if_true] at helper
  simp only [cM50Finish, enter, Prod.fst]
  rw [debug, if_pos enabled]
  simp only [Prod.snd]
  have called : IA64Slot.Event.debug ⟨i.ip, (realSlot i.ri).number⟩ ∈
      [IA64Slot.Event.debug ⟨i.ip, slot.number⟩] := List.mem_cons_self
  rw [if_pos called, helper]

def cM50CompleteBundle (cfg : M50Completion) (s : Joined α) (facts : IA64Tcg.Facts)
    (c : Context) (low high address : Word) (index : BitVec 2) : Option (M50End α) :=
  (cM50Packet low high address index).map fun packet =>
    cM50Finish cfg s packet.slot facts {c with stopAfter := packet.stopAfter}

theorem m50_preserving_completion (model : ConcreteCpu) (cfg : M50Completion) (s : Joined α)
    (facts : IA64Tcg.Facts) (c : Context) (low high address : Word) (index : BitVec 2)
    (packet : DahrPacket) (selected : sdmM50Packet low high address index = some packet) :
    let slot := packet.slot
    let localContext := { c with stopAfter := packet.stopAfter }
    (∃ result, cM50CompleteBundle cfg s facts c low high address index = some result ∧
      result.data = s.data) ∧
    (IA64Tcg.Sound s.data slot facts → EntryFacts s slot localContext →
      IA64ExceptionEntry.SDM.instructionDebugGate slot.ip
        (IA64Add.setEntry s.control (realSlot slot.ri)).psr cfg.breakpoints = false →
      (let noted := m50Noted s.control slot localContext.trackSuppression
       let live := m50Live noted (m50Cleared cfg noted localContext.trackSuppression)
       m50Implemented live localContext = true ∧ live.psr.getLsbD 40 = false) →
      cM50CompleteBundle cfg s facts c low high address index =
        some (m50ReferenceRetirement cfg s slot localContext)) := by
  simp only [cM50CompleteBundle, m50Packet_matches, selected, Option.map_some]
  exact ⟨⟨_, rfl, cM50Finish_preserves _ _ _ _ _⟩, fun sound atEntry debug ordinary =>
    congrArg some (m50RetirementTail cfg s packet.slot facts _ sound atEntry debug ordinary)⟩

theorem m50_debug_completion (model : ConcreteCpu) (cfg : M50Completion) (s : Joined α)
    (facts : IA64Tcg.Facts) (c : Context) (low high address : Word) (index : BitVec 2)
    (packet : DahrPacket) (selected : sdmM50Packet low high address index = some packet)
    (entry : EntryFacts s packet.slot {c with stopAfter := packet.stopAfter})
    (aligned : packet.slot.ip &&& 15 = 0) (ivaAligned : cfg.exceptionConfig.iva &&& 0x7fff = 0)
    (taken : IA64ExceptionEntry.SDM.instructionDebugGate packet.slot.ip
      (IA64Add.setEntry s.control (realSlot packet.slot.ri)).psr cfg.breakpoints = true) :
    let slot := realSlot packet.slot.ri
    let before := m50Before cfg (IA64Add.setEntry s.control slot)
    cM50CompleteBundle cfg s facts c low high address index =
      some (.debug s.data (IA64ExceptionEntry.SDM.instructionDebugEntry
        before ⟨packet.slot.ip, slot.number.setWidth 32, 0⟩)) := by
  simp only [cM50CompleteBundle, m50Packet_matches, selected, Option.map_some]
  exact congrArg some (m50DebugTaken cfg s packet.slot facts _ entry aligned ivaAligned taken)

theorem m50_data_and_completion :
    (∀ {α : Type} (model : ConcreteCpu) (cfg : M50Completion) (s : Joined α)
      (facts : IA64Tcg.Facts) (c : Context) (low high address : Word) (index : BitVec 2)
      (packet : DahrPacket), sdmM50Packet low high address index = some packet →
        let slot := packet.slot
        let localContext := { c with stopAfter := packet.stopAfter }
        (∃ result, cM50CompleteBundle cfg s facts c low high address index = some result ∧
          result.data = s.data) ∧
        (IA64Tcg.Sound s.data slot facts → EntryFacts s slot localContext →
          IA64ExceptionEntry.SDM.instructionDebugGate slot.ip
            (IA64Add.setEntry s.control (realSlot slot.ri)).psr cfg.breakpoints = false →
          (let noted := m50Noted s.control slot localContext.trackSuppression
           let live := m50Live noted (m50Cleared cfg noted localContext.trackSuppression)
           m50Implemented live localContext = true ∧ live.psr.getLsbD 40 = false) →
          cM50CompleteBundle cfg s facts c low high address index =
            some (m50ReferenceRetirement cfg s slot localContext))) ∧
    (∀ {α : Type} (model : ConcreteCpu) (cfg : M50Completion) (s : Joined α)
      (facts : IA64Tcg.Facts) (c : Context) (low high address : Word) (index : BitVec 2)
      (packet : DahrPacket), sdmM50Packet low high address index = some packet →
        EntryFacts s packet.slot {c with stopAfter := packet.stopAfter} →
        packet.slot.ip &&& 15 = 0 → cfg.exceptionConfig.iva &&& 0x7fff = 0 →
        IA64ExceptionEntry.SDM.instructionDebugGate packet.slot.ip
          (IA64Add.setEntry s.control (realSlot packet.slot.ri)).psr cfg.breakpoints = true →
        let slot := realSlot packet.slot.ri
        let before := m50Before cfg (IA64Add.setEntry s.control slot)
        cM50CompleteBundle cfg s facts c low high address index =
          some (.debug s.data (IA64ExceptionEntry.SDM.instructionDebugEntry
            before ⟨packet.slot.ip, slot.number.setWidth 32, 0⟩))) :=
  ⟨@m50_preserving_completion, @m50_debug_completion⟩
