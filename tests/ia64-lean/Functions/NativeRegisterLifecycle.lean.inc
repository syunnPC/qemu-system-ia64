/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace NativeRegisterLifecycle

open IA64Add
open IA64ExceptionEntry
local notation "Word" => BitVec 64
set_option maxHeartbeats 2000000

-- Read the startup facts from the native TB key.
private theorem firstKeyFacts (s : Joined α) (deferred : Bool)
    (valid : IA64Slot.SDM.ri s.control.psr < 3) :
    let key := cKeyFromState s deferred
    cEntryRi key = IA64Slot.SDM.ri s.control.psr ∧
    cKeyIc key = IA64Slot.SDM.collecting s.control.psr ∧
    cKeyDebug key = IA64Slot.SDM.instructionDebug s.control.psr ∧
    cKeyNatClear key = IA64Tcg.lookupNatClear s.data := by
  let psr := s.control.psr
  let n0 := s.data.natWord 0
  let n1 := s.data.natWord 1
  let group := s.control.groupStart
  change (psr >>> 41#64 &&& 3#64) < 3#64 at valid
  unfold cKeyFromState
  change
    cEntryRi (cNativeFlags psr n0 n1 group deferred) = IA64Slot.SDM.ri psr ∧
    cKeyIc (cNativeFlags psr n0 n1 group deferred) = IA64Slot.SDM.collecting psr ∧
    cKeyDebug (cNativeFlags psr n0 n1 group deferred) = IA64Slot.SDM.instructionDebug psr ∧
    cKeyNatClear (cNativeFlags psr n0 n1 group deferred) = ((n0 ||| n1) == 0)
  simp only [cEntryRi, cKeyIc, cKeyDebug, cKeyNatClear, cNativeFlags,
    IA64Slot.SDM.ri, IA64Slot.SDM.collecting, IA64Slot.SDM.instructionDebug] at *
  generalize psr = p at *
  generalize n0 = a
  generalize n1 = b
  generalize group = g
  bv_decide

def firstFlow (s : Joined α) (deferred : Bool) : IA64Tcg.Flow :=
  IA64Tcg.newFlow (cKeyNatClear (cKeyFromState s deferred))

theorem firstFacts (s : Joined α) (i : IA64Tcg.Slot) (deferred va pa stop : Bool)
    (native : s.control.psr.getLsbD 34 = false)
    (current : i.ip = cNativePc s.control)
    (restart : IA64Slot.SDM.ri s.control.psr = (realSlot i.ri).number) :
    cNativeTb s deferred = some (i.ip, cKeyFromState s deferred) ∧
      EntryFacts s i (cFirstContext (cKeyFromState s deferred) va pa stop) ∧
      IA64Tcg.Flow.Sound s.data (firstFlow s deferred) := by
  have valid : IA64Slot.SDM.ri s.control.psr < 3 := by
    rw [restart]
    cases realSlot i.ri <;> decide
  have chosen : cNativeTb s deferred = some (i.ip, cKeyFromState s deferred) := by
    have nativeKey : ¬ s.control.psr &&& (1#64 <<< 34#64) ≠ 0 := by
      generalize s.control.psr = p at native ⊢
      bv_decide
    unfold cNativeTb
    rw [if_neg]
    · rw [current]
    · exact nativeKey
  obtain ⟨ri, ic, debug, clear⟩ := firstKeyFacts s deferred valid
  have installed : (setEntry s.control (realSlot i.ri)).psr = s.control.psr := by
    change IA64Slot.SDM.withRI _ _ = _
    exact (IA64Slot.riUnchanged _ _ restart).symm
  refine ⟨chosen, ⟨current.symm, ?_, ?_, ?_, ?_⟩, ?_⟩
  · intro n eq
    exact ri.symm.trans (Option.some.inj eq)
  · intro b eq
    rw [installed]
    exact ic.symm.trans (Option.some.inj eq)
  · intro impossible _
    cases impossible
  · intro _
    rw [installed]
    exact debug
  · unfold firstFlow
    rw [clear]
    exact IA64Tcg.freshEntry_sound _ _ id

-- Record IIPA once per bundle. The register moves preserve all non-RI PSR bits.
-- The next bundle starts with a fresh record request from the translator loop.
def following (c : Context) (i j : IA64Tcg.Slot) (va pa stop : Bool) : Context :=
  let trackIipa := c.knownIC.getD true
  let next := cFollowingScalarContext c (realSlot j.ri).number trackIipa false va pa stop
  { next with record := if (realSlot i.ri).number = 2 then true else next.record }

theorem retirementProjection (s t : Joined α) (i : IA64Tcg.Slot) (c : Context)
    (body : IA64Tcg.Outcome α) (executed stop : Bool)
    (noSuppression : c.trackSuppression = false)
    (reached : referenceSlot s i body c = .retirement t executed stop) :
    IA64Tcg.Reaches body t.data ∧
      t.control = IA64Slot.SDM.restart
        {setEntry s.control (realSlot i.ri) with
          lastSuccess := IA64Slot.SDM.success (setEntry s.control (realSlot i.ri)) i.ip}
        i.ip (realSlot i.ri) false := by
  unfold referenceSlot at reached
  by_cases debug : IA64Slot.SDM.instructionDebug (setEntry s.control (realSlot i.ri)).psr = true
  · simp only [debug, if_true] at reached
    contradiction
  simp only [debug, if_false, savedAtEntry, noSuppression, Bool.false_eq_true] at reached
  cases body with
  | fault => contradiction
  | committed data =>
    simp only [referenceRetire, noSuppression, Bool.false_and, Bool.false_eq_true, if_false] at reached
    by_cases traps : (c.trapDynamic || c.singleStepFlag ||
        !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = true
    · rw [if_pos traps] at reached
      contradiction
    · rw [if_neg traps] at reached
      cases reached
      exact ⟨Or.inl rfl, rfl⟩
  | nullified data =>
    simp only [referenceRetire, noSuppression, Bool.false_and, Bool.false_eq_true, if_false] at reached
    by_cases traps : (c.trapDynamic || c.singleStepFlag ||
        !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = true
    · rw [if_pos traps] at reached
      contradiction
    · rw [if_neg traps] at reached
      cases reached
      exact ⟨Or.inr rfl, rfl⟩

theorem successorEntry (s t : Joined α) (i j : IA64Tcg.Slot) (c : Context)
    (body : IA64Tcg.Outcome α) (executed stop va pa stopNext : Bool)
    (entry : EntryFacts s i c) (noSuppression : c.trackSuppression = false)
    (adjacent : IA64Slot.SDM.successor i.ip (realSlot i.ri) false =
      ⟨j.ip, (realSlot j.ri).number⟩)
    (ipSame : (realSlot i.ri).number ≠ 2 → j.ip = i.ip)
    (reached : referenceSlot s i body c = .retirement t executed stop) :
    EntryFacts t j (following c i j va pa stopNext) := by
  obtain ⟨_, after⟩ := retirementProjection s t i c body executed stop noSuppression reached
  let entered := setEntry s.control (realSlot i.ri)
  have actual : t.control =
      { entered with
        ip := j.ip
        psr := IA64Slot.SDM.withRI entered.psr (realSlot j.ri).number
        lastSuccess := IA64Slot.SDM.success entered i.ip } := by
    rw [after]
    unfold IA64Slot.SDM.restart
    rw [adjacent]
  have flags (psr bits : Word) (bounded : bits < 4) :
      let updated := IA64Slot.SDM.withRI (IA64Slot.SDM.withRI psr bits) bits
      IA64Slot.SDM.collecting updated = IA64Slot.SDM.collecting psr ∧
        IA64Slot.SDM.instructionDebug updated = IA64Slot.SDM.instructionDebug psr := by
    simp only [IA64Slot.SDM.withRI, IA64Slot.SDM.collecting, IA64Slot.SDM.instructionDebug]
    bv_decide
  have tracked : (following c i j va pa stopNext).knownRI = some (realSlot j.ri).number := by
    rfl
  have sameIc : (following c i j va pa stopNext).knownIC = c.knownIC := by
    rfl
  have sameDebug :
      (following c i j va pa stopNext).debugDynamic = c.debugDynamic ∧
      (following c i j va pa stopNext).debugFlag = c.debugFlag := by
    exact ⟨rfl, rfl⟩
  have projected :
      IA64Slot.SDM.collecting (setEntry t.control (realSlot j.ri)).psr =
        IA64Slot.SDM.collecting entered.psr ∧
      IA64Slot.SDM.instructionDebug (setEntry t.control (realSlot j.ri)).psr =
        IA64Slot.SDM.instructionDebug entered.psr := by
    rw [actual]
    exact flags entered.psr (realSlot j.ri).number (slotIndexBound (realSlot j.ri))
  refine ⟨congrArg IA64Slot.State.ip actual, ?_, ?_, ?_, ?_⟩
  · rw [tracked]
    intro n eq
    rw [actual]
    exact (psrInstalledRI entered (realSlot j.ri)).trans (Option.some.inj eq)
  · rw [sameIc]
    intro b h
    exact projected.1.trans (entry.collecting b h)
  · intro off ic
    have same : (realSlot i.ri).number ≠ 2 := by
      by_cases h : (realSlot i.ri).number = 2
      · simp [following, h] at off
      · exact h
    rw [actual, ipSame same]
    simp [IA64Slot.SDM.success, projected.1.symm.trans ic]
  · rw [sameDebug.1, sameDebug.2]
    intro static
    exact (entry.debug static).trans projected.2.symm

-- Project the C predicate cache's per-register lookup and masked invalidation.
-- Mask bit zero is ignored and a proven-false instruction leaves facts intact.
def writeFlow (flow : IA64Tcg.Flow) (i : IA64Tcg.Slot) (mask : Word) : IA64Tcg.Flow :=
  if flow.pred i.qp = some false then flow
  else {flow with pred := fun p => if p ≠ 0 ∧ mask.getLsbD p.val then none else flow.pred p}

def predState (s : IA64Tcg.State α) (value mask : Word) (rrb : Nat) : IA64Tcg.State α :=
  {s with pr := fun p =>
    if p = 0 then true
    else if mask.getLsbD (NativeRegisters.physicalIndex p.val rrb)
      then value.getLsbD (NativeRegisters.physicalIndex p.val rrb) else s.pr p}

theorem writeFlow_sound (s : IA64Tcg.State α) (flow : IA64Tcg.Flow) (i : IA64Tcg.Slot)
    (value mask : Word) (rrb : Nat)
    (prior : IA64Tcg.Flow.Sound s flow) (uniform : NativeRegisters.uniformRotatingMask mask) :
    IA64Tcg.Flow.Sound
      (if IA64Tcg.SDM.qualified s i.qp then predState s value mask rrb else s)
      (writeFlow flow i mask) := by
  by_cases off : flow.pred i.qp = some false
  · have disabled := prior.1 i.qp false off
    simpa [writeFlow, off, disabled] using prior
  unfold writeFlow
  rw [if_neg off]
  cases executed : IA64Tcg.SDM.qualified s i.qp with
  | false =>
    refine ⟨?_, ?_⟩
    · intro p b known
      change (if p ≠ 0 ∧ mask.getLsbD p.val = true then none else flow.pred p) = some b at known
      by_cases clears : p ≠ 0 ∧ mask.getLsbD p.val = true
      · rw [if_pos clears] at known
        contradiction
      · exact prior.1 p b (by rwa [if_neg clears] at known)
    · exact prior.2
  | true =>
    refine ⟨?_, ?_⟩
    · intro p b known
      change (if p ≠ 0 ∧ mask.getLsbD p.val = true then none else flow.pred p) = some b at known
      by_cases clears : p ≠ 0 ∧ mask.getLsbD p.val = true
      · rw [if_pos clears] at known
        contradiction
      · have original := prior.1 p b (by rwa [if_neg clears] at known)
        by_cases zero : p = 0
        · simpa [IA64Tcg.SDM.qualified, zero] using original
        have clear : mask.getLsbD p.val = false := by
          cases m : mask.getLsbD p.val
          · rfl
          · exact False.elim (clears ⟨zero, m⟩)
        have bit := NativeRegisters.retainedPr_mapped mask uniform rrb p.val p.isLt clear
        simpa [predState, IA64Tcg.SDM.qualified, zero, bit] using original
    · exact prior.2

-- These are exactly the register-flow effects of the five selected forms.
-- The auxiliary branch file is opaque to predicate, NaT, frame and dirty facts.
inductive Transfer (α : Type) where
  | alu (op : IA64Tcg.Alu)
  | readGr (value : Word)
  | writeBr (branchState : α)
  | writePr (value : Word) (mask : NativeRegisters.PredicateMoveMask) (rrb : Nat)

def Transfer.nextFlow (op : Transfer α) (flow : IA64Tcg.Flow) (i : IA64Tcg.Slot) : IA64Tcg.Flow :=
  match op with
  | .alu op => IA64Tcg.nextFlow flow op i
  | .readGr _ => NativeBranchRead.readFlow flow i
  | .writeBr _ => flow
  | .writePr _ mask _ => writeFlow flow i mask.word

-- A first helper request terminates this trace. NaT-consuming transfers only
-- contribute a state when the executed source was clear.
def Transfer.outcome (op : Transfer α) (s : IA64Tcg.State α) (i : IA64Tcg.Slot) :
    IA64Tcg.Outcome α :=
  match op with
  | .alu op => IA64Tcg.sdStep s i op
  | .readGr value => NativeBranchRead.sdmReadData s i value
  | .writeBr branchState =>
    if !IA64Tcg.SDM.qualified s i.qp then .nullified s
    else if IA64Tcg.SDM.nat s i.dst then .fault .illegal i.ip i.ri i.raw s
    else .committed {s with other := branchState}
  | .writePr value descriptor rrb =>
    if !IA64Tcg.SDM.qualified s i.qp then .nullified s
    else
      match descriptor with
      | .masked _ =>
        if IA64Tcg.SDM.nat s i.dst then .fault .illegal i.ip i.ri i.raw s
        else .committed (predState s value descriptor.word rrb)
      | .rotating => .committed (predState s value descriptor.word rrb)

theorem transferFlow_sound (s t : IA64Tcg.State α) (i : IA64Tcg.Slot) (flow : IA64Tcg.Flow)
    (op : Transfer α) (prior : IA64Tcg.Flow.Sound s flow)
    (reached : IA64Tcg.Reaches (op.outcome s i) t) :
    IA64Tcg.Flow.Sound t (op.nextFlow flow i) := by
  cases op with
  | alu op =>
    obtain ⟨rfl, legal⟩ := IA64Tcg.reachedProjection s t i op _ rfl reached
    exact IA64Tcg.stepPreservesFacts s i op flow prior legal
  | readGr value =>
    exact NativeBranchRead.readFlowPreservesFacts s t i flow value prior reached
  | writeBr branchState =>
    cases qp : IA64Tcg.SDM.qualified s i.qp
    · simp [Transfer.outcome, IA64Tcg.Reaches, qp] at reached
      simpa [Transfer.nextFlow, ← reached] using prior
    · cases nat : IA64Tcg.SDM.nat s i.dst
      · simp [Transfer.outcome, IA64Tcg.Reaches, qp, nat] at reached
        simpa [Transfer.nextFlow, ← reached] using prior
      · simp [Transfer.outcome, IA64Tcg.Reaches, qp, nat] at reached
  | writePr value descriptor rrb =>
    have uniform : NativeRegisters.uniformRotatingMask descriptor.word := by
      cases descriptor with
      | masked raw =>
        simpa [NativeRegisters.PredicateMoveMask.word, NativeRegisters.decodedPrMask_matches]
          using NativeRegisters.prMask17_uniform raw
      | rotating => exact NativeRegisters.rotateMask_uniform
    have sound := writeFlow_sound s flow i value descriptor.word rrb prior uniform
    cases qp : IA64Tcg.SDM.qualified s i.qp
    · simp [Transfer.outcome, IA64Tcg.Reaches, qp] at reached
      simpa [Transfer.nextFlow, qp, ← reached] using sound
    cases descriptor with
    | masked raw =>
      cases nat : IA64Tcg.SDM.nat s i.dst
      · simp [Transfer.outcome, IA64Tcg.Reaches, qp, nat] at reached
        simpa [Transfer.nextFlow, qp, ← reached] using sound
      · simp [Transfer.outcome, IA64Tcg.Reaches, qp, nat] at reached
    | rotating =>
      simp [Transfer.outcome, IA64Tcg.Reaches, qp] at reached
      simpa [Transfer.nextFlow, qp, ← reached] using sound

def writeOutcome (s : IA64Tcg.State α) (i : IA64Tcg.Slot) : NativeRegisterWrite.Data α → IA64Tcg.Outcome α
  | .committed t => .committed t
  | .nullified t => .nullified t
  | .natRequest => .fault .illegal i.ip i.ri i.raw s

theorem branchRead_outcome (s : IA64Tcg.State NativeBranchRead.Branches)
    (i : NativeBranchRead.Instruction) (flow : IA64Tcg.Flow)
    (sound : IA64Tcg.Flow.Sound s flow)
    (raw : FullDecodeSpec.Slot) (ip : Word) (index : BitVec 2)
    (record : i = NativeBranchRead.sdmRecord raw ip index) :
    NativeBranchRead.emittedData s i (flow.facts i.slot) =
      (Transfer.readGr (s.other i.branch)).outcome s i.slot := by
  subst i
  exact NativeBranchRead.emittedData_matches _ _ _ _ _ (flow.soundAt s _ sound)

theorem predicateRead_outcome (s : IA64Tcg.State NativePredicateRead.RenameBase)
    (flow : IA64Tcg.Flow) (sound : IA64Tcg.Flow.Sound s flow)
    (raw : FullDecodeSpec.Slot) (ip : Word) (index : BitVec 2) :
    let i := NativePredicateRead.sdmRecord raw ip index
    NativePredicateRead.emittedData s i (flow.facts i) =
      (Transfer.readGr (NativePredicateRead.sdmValue s)).outcome s i :=
  NativePredicateRead.emittedData_matches _ _ _ _ _ (flow.soundAt s _ sound)

theorem branchWrite_outcome (s : IA64Tcg.State NativeBranchRead.Branches)
    (i : NativeBranchRead.Instruction) (flow : IA64Tcg.Flow)
    (sound : IA64Tcg.Flow.Sound s flow) :
    writeOutcome s i.slot (NativeBranchWrite.emittedData s i (flow.facts i.slot)) =
      (Transfer.writeBr (IA64Tcg.update s.other i.branch (IA64Tcg.SDM.value s i.slot.dst))).outcome s i.slot := by
  rw [NativeBranchWrite.emittedData_matches _ _ _ (flow.soundAt s _ sound)]
  unfold NativeBranchWrite.sdmData Transfer.outcome
  split
  · rfl
  · split <;> rfl

theorem predicateWrite_outcome (s : IA64Tcg.State NativePredicateRead.RenameBase)
    (flow : IA64Tcg.Flow) (sound : IA64Tcg.Flow.Sound s flow)
    (raw : FullDecodeSpec.Slot) (ip : Word) (index : BitVec 2) :
    let i := NativePredicateWrite.sdmRecord raw ip index
    writeOutcome s i (NativePredicateWrite.emittedData s i (flow.facts i)) =
      (Transfer.writePr (IA64Tcg.SDM.value s i.dst) (.masked raw) s.other).outcome s i := by
  intro i
  rw [NativePredicateWrite.emittedData_matches _ _ _ (flow.soundAt s _ sound)]
  unfold NativePredicateWrite.sdmData
  cases qp : IA64Tcg.SDM.qualified s i.qp
  · simp [Transfer.outcome, writeOutcome, qp]
  · cases nat : IA64Tcg.SDM.nat s i.dst
    · have enc : i.imm = NativeRegisters.decodedPrMask raw := by
        simp [i, NativePredicateWrite.sdmRecord, NativeRegisters.decodedPrMask_matches]
      simp [NativePredicateWrite.sdmWrite, Transfer.outcome, qp, nat, writeOutcome,
        predState, NativeRegisters.PredicateMoveMask.word, ← enc]
    · simp [NativePredicateWrite.sdmWrite, Transfer.outcome, qp, nat, writeOutcome]

theorem rotatingWrite_outcome (s : IA64Tcg.State NativePredicateRead.RenameBase)
    (i : IA64Tcg.Slot) (flow : IA64Tcg.Flow) (sound : IA64Tcg.Flow.Sound s flow) :
    NativePredicateRotate.emittedData s i (flow.facts i) =
      (Transfer.writePr i.imm .rotating s.other).outcome s i := by
  rw [NativePredicateRotate.emittedData_matches _ _ _ (flow.soundAt s _ sound)]
  unfold NativePredicateRotate.sdmData Transfer.outcome
  cases qp : IA64Tcg.SDM.qualified s i.qp
  · simp [qp]
  · simp only [qp, if_true, not_true_eq_false, Bool.false_eq_true, if_false,
      IA64Tcg.Outcome.committed.injEq]
    unfold NativePredicateRotate.sdmWrite predState
    congr 1
    congr 1
    funext p
    by_cases zero : p = 0
    · simp [zero]
    have mask (k : Fin 64) :
        NativeRegisters.rotatingWriteMask.getLsbD k.val = decide (16 ≤ k.val) := by decide +revert
    by_cases low : p.val < 16
    · have index : NativeRegisters.physicalIndex p.val s.other = p.val := by
        simp [NativeRegisters.physicalIndex, low]
      have clear : NativeRegisters.rotatingWriteMask.getLsbD p.val = false :=
        (mask p).trans (decide_eq_false (by omega))
      simp only [zero, low, if_false, if_true, NativeRegisters.PredicateMoveMask.word, index,
        clear, Bool.false_eq_true]
    · have lo : 16 ≤ NativeRegisters.physicalIndex p.val s.other := by
        simp [NativeRegisters.physicalIndex, low]
      have hi : NativeRegisters.physicalIndex p.val s.other < 64 := by
        have b := Nat.mod_lt (p.val - 16 + s.other % 48) (by decide : 0 < 48)
        simp [NativeRegisters.physicalIndex, low]
        omega
      let k : Fin 64 := ⟨NativeRegisters.physicalIndex p.val s.other, hi⟩
      have set : NativeRegisters.rotatingWriteMask.getLsbD (NativeRegisters.physicalIndex p.val s.other) = true :=
        (mask k).trans (decide_eq_true lo)
      simp [zero, low, NativeRegisters.PredicateMoveMask.word, set]



def mapAux (f : α → β) (s : IA64Tcg.State α) : IA64Tcg.State β :=
  ⟨s.gr, s.natWord, s.pr, s.dirty, s.sof, f s.other⟩

def mapOutcome (f : α → β) : IA64Tcg.Outcome α → IA64Tcg.Outcome β
  | .committed s => .committed (mapAux f s)
  | .nullified s => .nullified (mapAux f s)
  | .fault kind ip ri raw s => .fault kind ip ri raw (mapAux f s)

def Transfer.map (f : α → β) : Transfer α → Transfer β
  | .alu op => .alu op
  | .readGr value => .readGr value
  | .writeBr branchState => .writeBr (f branchState)
  | .writePr value mask rrb => .writePr value mask rrb

theorem mapTransfer (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (op : Transfer α) (f : α → β) :
    mapOutcome f (op.outcome s i) = (op.map f).outcome (mapAux f s) i := by
  have qp : IA64Tcg.SDM.qualified (mapAux f s) i.qp = IA64Tcg.SDM.qualified s i.qp := rfl
  have nat : IA64Tcg.SDM.nat (mapAux f s) i.dst = IA64Tcg.SDM.nat s i.dst := rfl
  have target : IA64Tcg.SDM.legalTarget (mapAux f s) i.dst = IA64Tcg.SDM.legalTarget s i.dst := rfl
  cases op with
  | alu op =>
    have prep : IA64Tcg.SDM.prepare (mapAux f s) i = IA64Tcg.SDM.prepare s i := rfl
    simp only [Transfer.map, Transfer.outcome, IA64Tcg.sdStep, prep]
    cases IA64Tcg.SDM.prepare s i <;> rfl
  | readGr value =>
    simp only [Transfer.map, Transfer.outcome, NativeBranchRead.sdmReadData, qp, target]
    split
    · rfl
    · split <;> rfl
  | writeBr val =>
    simp only [Transfer.map, Transfer.outcome, qp, nat]
    split
    · rfl
    · split <;> rfl
  | writePr value mask rrb =>
    simp only [Transfer.map, Transfer.outcome, qp, nat]
    split
    · rfl
    · cases mask with
      | masked raw =>
        by_cases tagged : IA64Tcg.SDM.nat s i.dst = true
        · simp [tagged, mapOutcome]
        · simp [tagged, mapOutcome, mapAux, predState]
      | rotating => rfl

theorem mapTransferFlow (op : Transfer α) (f : α → β) (flow : IA64Tcg.Flow) (i : IA64Tcg.Slot) :
    (op.map f).nextFlow flow i = op.nextFlow flow i := by
  cases op <;> rfl

theorem auxRoundtrip (s : IA64Tcg.State α) (read : α → β) (write : β → α)
    (keeps : write (read s.other) = s.other) :
    mapAux write (mapAux read s) = s := by
  cases s
  simp_all [mapAux]

abbrev BundleBytes := BitVec 64 × BitVec 64

open FullDecodeSpec FullDecodeImplementation in
inductive BaseEffect : {α : Type} → IA64Tcg.State α → IA64Tcg.Slot → IA64Tcg.Flow →
    IA64Tcg.Outcome α → IA64Tcg.Flow → BundleBytes → Bool → Prop where
  | scalar {α : Type} (s : IA64Tcg.State α) (flow : IA64Tcg.Flow)
      (tag : IA64Alu.Opcode) (low high ip : Word) (index : BitVec 2)
      (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
        (IA64Alu.format tag) low high index)
      (i : IA64Tcg.Slot) (record : i = IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index))
      (source : IA64Tcg.SDM.qualified s i.qp = true → IA64Tcg.SDM.definedSources s i (IA64Alu.operation tag)) :
      BaseEffect s i flow (IA64Alu.chosenData tag s i (flow.facts i))
        (IA64Tcg.nextFlow flow (IA64Alu.operation tag) i) (low, high) (cStop (templateBits low) index)
  | fromBranch (s : IA64Tcg.State NativeBranchRead.Branches) (flow : IA64Tcg.Flow)
      (low high ip : Word) (index : BitVec 2) (encoding : NativeBranchRead.sdmEncoding low high index)
      (insn : NativeBranchRead.Instruction)
      (record : insn = NativeBranchRead.projected (bundleMOV_BRGR low high ip index)) :
      BaseEffect s insn.slot flow (NativeBranchRead.emittedData s insn (flow.facts insn.slot))
        (NativeBranchRead.readFlow flow insn.slot) (low, high) (cStop (templateBits low) index)
  | fromPredicate (s : IA64Tcg.State NativePredicateRead.RenameBase) (flow : IA64Tcg.Flow)
      (low high ip : Word) (index : BitVec 2) (encoding : NativePredicateRead.sdmEncoding low high index)
      (i : IA64Tcg.Slot) (record : i = NativePredicateRead.projected (bundleMOV_PRGR low high ip index)) :
      BaseEffect s i flow (NativePredicateRead.emittedData s i (flow.facts i))
        (NativeBranchRead.readFlow flow i) (low, high) (cStop (templateBits low) index)
  | toBranch (s : IA64Tcg.State NativeBranchRead.Branches) (flow : IA64Tcg.Flow)
      (low high ip : Word) (index : BitVec 2) (encoding : NativeBranchWrite.sdmEncoding low high index)
      (insn : NativeBranchRead.Instruction)
      (record : insn = NativeBranchWrite.projected (bundleMOV_GRBR low high ip index))
      (source : NativeRegisterWrite.sourceDefined s insn.slot) :
      BaseEffect s insn.slot flow (writeOutcome s insn.slot
        (NativeBranchWrite.emittedData s insn (flow.facts insn.slot))) flow (low, high) (cStop (templateBits low) index)
  | toPredicate (s : IA64Tcg.State NativePredicateRead.RenameBase) (flow : IA64Tcg.Flow)
      (low high ip : Word) (index : BitVec 2) (encoding : NativePredicateWrite.sdmEncoding low high index)
      (i : IA64Tcg.Slot) (record : i = NativePredicateWrite.projected (bundleMOV_GRPR low high ip index))
      (source : NativeRegisterWrite.sourceDefined s i) :
      BaseEffect s i flow (writeOutcome s i (NativePredicateWrite.emittedData s i (flow.facts i)))
        (writeFlow flow i (.masked (slotBits low high index) : NativeRegisters.PredicateMoveMask).word)
        (low, high) (cStop (templateBits low) index)
  | toRotatingPredicate (s : IA64Tcg.State NativePredicateRead.RenameBase) (flow : IA64Tcg.Flow)
      (low high ip : Word) (index : BitVec 2) (encoding : NativePredicateRotate.sdmEncoding low high index)
      (i : IA64Tcg.Slot) (record : i = NativePredicateRotate.projected (bundleMOV_PR_ROT_IMM low high ip index)) :
      BaseEffect s i flow (NativePredicateRotate.emittedData s i (flow.facts i))
        (writeFlow flow i NativeRegisters.PredicateMoveMask.rotating.word) (low, high) (cStop (templateBits low) index)

structure RegisterFiles where
  branches : NativeBranchRead.Branches
  predicateBase : NativePredicateRead.RenameBase

inductive SourceEffect : {α : Type} → IA64Tcg.State α → IA64Tcg.Slot → IA64Tcg.Flow →
    IA64Tcg.Outcome α → IA64Tcg.Flow → BundleBytes → Bool → Prop where
  | direct {s : IA64Tcg.State α} {i : IA64Tcg.Slot} {before after : IA64Tcg.Flow}
      {body : IA64Tcg.Outcome α} {bytes : BundleBytes} {stop : Bool}
      (effect : BaseEffect s i before body after bytes stop) : SourceEffect s i before body after bytes stop

  | branchView {s : IA64Tcg.State RegisterFiles} {i : IA64Tcg.Slot} {before after : IA64Tcg.Flow}
      {body : IA64Tcg.Outcome NativeBranchRead.Branches} {bytes : BundleBytes} {stop : Bool}
      (effect : BaseEffect (mapAux RegisterFiles.branches s) i before body after bytes stop) :
      SourceEffect s i before (mapOutcome (fun branches => {s.other with branches}) body) after bytes stop
  | predicateView {s : IA64Tcg.State RegisterFiles} {i : IA64Tcg.Slot} {before after : IA64Tcg.Flow}
      {body : IA64Tcg.Outcome NativePredicateRead.RenameBase} {bytes : BundleBytes} {stop : Bool}
      (effect : BaseEffect (mapAux RegisterFiles.predicateBase s) i before body after bytes stop) :
      SourceEffect s i before (mapOutcome (fun predicateBase => {s.other with predicateBase}) body) after bytes stop


open FullDecodeSpec in
theorem baseEffect_normalized {s : IA64Tcg.State α} {i : IA64Tcg.Slot} {flow next : IA64Tcg.Flow}
    {body : IA64Tcg.Outcome α} {bytes : BundleBytes} {stop : Bool} (effect : BaseEffect s i flow body next bytes stop)
    (sound : IA64Tcg.Flow.Sound s flow) :
    ∃ op : Transfer α, body = op.outcome s i ∧ next = op.nextFlow flow i := by
  cases effect with
  | scalar s flow tag low high ip index encoding insn record source =>
    exact ⟨.alu (IA64Alu.operation tag), IA64Alu.chosenData_eq _ _ _ _ (flow.soundAt s _ sound), rfl⟩
  | fromBranch s flow low high ip index encoding insn record =>
    rw [record]
    have decoded := NativeBranchRead.decodedRecord_matches low high ip index
      ((NativeBranchRead.selected_iff low high ip index).mpr encoding)
    rw [decoded]
    exact ⟨.readGr _, branchRead_outcome s _ flow sound (slotBits low high index) ip index rfl, rfl⟩
  | fromPredicate s flow low high ip index encoding insn record =>
    rw [record]
    rw [NativePredicateRead.decodedRecord_matches low high ip index encoding]
    exact ⟨.readGr _, predicateRead_outcome s flow sound (slotBits low high index) ip index, rfl⟩
  | toBranch s flow low high ip index encoding insn record source =>
    rw [record]
    rw [NativeBranchWrite.decodedRecord_matches low high ip index encoding]
    exact ⟨.writeBr _, branchWrite_outcome s _ flow sound, rfl⟩
  | toPredicate s flow low high ip index encoding insn record source =>
    rw [record]
    rw [NativePredicateWrite.decodedRecord_matches low high ip index encoding]
    exact ⟨.writePr _ (.masked (slotBits low high index)) s.other,
      predicateWrite_outcome s flow sound (slotBits low high index) ip index, rfl⟩
  | toRotatingPredicate s flow low high ip index encoding insn record =>
    rw [record]
    rw [NativePredicateRotate.decodedRecord_matches low high ip index encoding]
    exact ⟨.writePr _ .rotating s.other, rotatingWrite_outcome s _ flow sound, rfl⟩

private theorem projectedEffect_normalized {s : IA64Tcg.State α} {i : IA64Tcg.Slot}
    {flow next : IA64Tcg.Flow} {body : IA64Tcg.Outcome β} {bytes : BundleBytes} {stop : Bool}
    (read : α → β) (write : β → α) (keeps : write (read s.other) = s.other)
    (effect : BaseEffect (mapAux read s) i flow body next bytes stop)
    (sound : IA64Tcg.Flow.Sound s flow) :
    ∃ op : Transfer α, mapOutcome write body = op.outcome s i ∧ next = op.nextFlow flow i := by
  have projected : IA64Tcg.Flow.Sound (mapAux read s) _ := sound
  obtain ⟨op, equation, update⟩ := baseEffect_normalized effect projected
  refine ⟨op.map write, ?_, update.trans (mapTransferFlow op write _ i).symm⟩
  rw [equation, mapTransfer, auxRoundtrip s read write keeps]

theorem sourceEffect_normalized {s : IA64Tcg.State α} {i : IA64Tcg.Slot} {flow next : IA64Tcg.Flow}
    {body : IA64Tcg.Outcome α} {bytes : BundleBytes} {stop : Bool} (effect : SourceEffect s i flow body next bytes stop)
    (sound : IA64Tcg.Flow.Sound s flow) :
    ∃ op : Transfer α, body = op.outcome s i ∧ next = op.nextFlow flow i := by
  cases effect with
  | direct effect => exact baseEffect_normalized effect sound
  | branchView effect =>
    refine projectedEffect_normalized RegisterFiles.branches _ ?_ effect sound
    rename_i current body
    cases current.other
    rfl
  | predicateView effect =>
    refine projectedEffect_normalized RegisterFiles.predicateBase _ ?_ effect sound
    rename_i current body
    cases current.other
    rfl

-- A trace begins with the native TB key and keeps the observed ordinary
-- retirements at adjacent slots. Helper requests end that trace.
inductive Trace (α : Type) : Joined α → IA64Tcg.Slot → IA64Tcg.Flow → Context → Prop where
  | first (s : Joined α) (i : IA64Tcg.Slot) (deferred va pa stop : Bool)
      (native : s.control.psr.getLsbD 34 = false)
      (pc : i.ip = cNativePc s.control)
      (ri : IA64Slot.SDM.ri s.control.psr = (realSlot i.ri).number) :
      Trace α s i (firstFlow s deferred) (cFirstContext (cKeyFromState s deferred) va pa stop)
  | next {s t : Joined α} {i j : IA64Tcg.Slot} {flow next : IA64Tcg.Flow} {c : Context}
      {body : IA64Tcg.Outcome α} {bytes : BundleBytes} (executed stop va pa stopNext : Bool)
      (priorTrace : Trace α s i flow c)
      (effect : SourceEffect s.data i flow body next bytes c.stopAfter)
      (noSuppression : c.trackSuppression = false)
      (adjacent : IA64Slot.SDM.successor i.ip (realSlot i.ri) false =
        ⟨j.ip, (realSlot j.ri).number⟩)
      (retired : emittedSlot s i body c = .retirement t executed stop) :
      Trace α t j next (following c i j va pa stopNext)

theorem traceFacts {s : Joined α} {i : IA64Tcg.Slot} {flow : IA64Tcg.Flow} {c : Context}
    (trace : Trace α s i flow c) : EntryFacts s i c ∧ IA64Tcg.Flow.Sound s.data flow := by
  induction trace with
  | first s i deferred va pa stop native ip ri =>
    exact (firstFacts s i deferred va pa stop native ip ri).2
  | @next s t i j flow next c body bytes executed stop va pa stopNext priorTrace effect noSuppression adjacent retired ih =>
    obtain ⟨op, bodyEq, nextEq⟩ := sourceEffect_normalized effect ih.2
    have observed := (emittedSlot_eq s i body c ih.1).symm.trans retired
    have same : (realSlot i.ri).number ≠ 2 → j.ip = i.ip := by
      intro continues
      have step := congrArg IA64Slot.Address.bundle adjacent
      cases h : realSlot i.ri with
      | first => simpa [h, IA64Slot.SDM.successor] using step.symm
      | second => simpa [h, IA64Slot.SDM.successor] using step.symm
      | third => exact False.elim (continues (congrArg IA64Slot.Slot.number h))
    have data := (retirementProjection s t i c _ _ _ noSuppression observed).1
    rw [bodyEq] at data
    rw [nextEq]
    exact ⟨successorEntry s t i j c _ _ _ _ _ _ ih.1 noSuppression adjacent same observed,
      transferFlow_sound s.data t.data i flow op ih.2 data⟩

theorem branchReadAtTrace (low high ip : Word) (index : BitVec 2)
    (s : Joined NativeBranchRead.Branches) (flow : IA64Tcg.Flow) (c : Context)
    (encoding : NativeBranchRead.sdmEncoding low high index)
    (trace : Trace _ s
      (NativeBranchRead.projected (FullDecodeImplementation.bundleMOV_BRGR low high ip index)).slot flow
      {c with stopAfter := FullDecodeImplementation.cStop (FullDecodeSpec.templateBits low) index}) :
    let i := (NativeBranchRead.projected (FullDecodeImplementation.bundleMOV_BRGR low high ip index)).slot
    NativeBranchRead.emittedBundle low high ip index s (flow.facts i) c =
      NativeBranchRead.sdmBundle low high ip index s c := by
  have facts := traceFacts trace
  exact NativeBranchRead.bundle_matches _ _ _ _ _ _ _ encoding (flow.soundAt s.data _ facts.2) facts.1

theorem predicateReadAtTrace (low high ip : Word) (index : BitVec 2)
    (s : Joined NativePredicateRead.RenameBase) (flow : IA64Tcg.Flow) (c : Context)
    (encoding : NativePredicateRead.sdmEncoding low high index)
    (trace : Trace _ s
      (NativePredicateRead.projected (FullDecodeImplementation.bundleMOV_PRGR low high ip index)) flow
      {c with stopAfter := FullDecodeImplementation.cStop (FullDecodeSpec.templateBits low) index}) :
    let i := NativePredicateRead.projected (FullDecodeImplementation.bundleMOV_PRGR low high ip index)
    NativePredicateRead.emittedBundle low high ip index s (flow.facts i) c =
      NativePredicateRead.sdmBundle low high ip index s c := by
  have facts := traceFacts trace
  exact NativePredicateRead.bundle_matches _ _ _ _ _ _ _ encoding (flow.soundAt s.data _ facts.2) facts.1

theorem branchWriteAtTrace (low high ip : Word) (index : BitVec 2)
    (s : Joined NativeBranchRead.Branches) (flow : IA64Tcg.Flow) (c : Context)
    (encoding : NativeBranchWrite.sdmEncoding low high index)
    (source : NativeRegisterWrite.sourceDefined s.data
      (NativeBranchWrite.projected (FullDecodeImplementation.bundleMOV_GRBR low high ip index)).slot)
    (trace : Trace _ s
      (NativeBranchWrite.projected (FullDecodeImplementation.bundleMOV_GRBR low high ip index)).slot flow
      {c with stopAfter := FullDecodeImplementation.cStop (FullDecodeSpec.templateBits low) index}) :
    let i := (NativeBranchWrite.projected (FullDecodeImplementation.bundleMOV_GRBR low high ip index)).slot
    NativeBranchWrite.emittedBundle low high ip index s (flow.facts i) c =
      NativeBranchWrite.sdmBundle low high ip index s c := by
  have facts := traceFacts trace
  exact NativeBranchWrite.bundle_matches _ _ _ _ _ _ _ encoding source (flow.soundAt s.data _ facts.2) facts.1

theorem predicateWriteAtTrace (low high ip : Word) (index : BitVec 2)
    (s : Joined NativePredicateRead.RenameBase) (flow : IA64Tcg.Flow) (c : Context)
    (encoding : NativePredicateWrite.sdmEncoding low high index)
    (source : NativeRegisterWrite.sourceDefined s.data
      (NativePredicateWrite.projected (FullDecodeImplementation.bundleMOV_GRPR low high ip index)))
    (trace : Trace _ s
      (NativePredicateWrite.projected (FullDecodeImplementation.bundleMOV_GRPR low high ip index)) flow
      {c with stopAfter := FullDecodeImplementation.cStop (FullDecodeSpec.templateBits low) index}) :
    let i := NativePredicateWrite.projected (FullDecodeImplementation.bundleMOV_GRPR low high ip index)
    NativePredicateWrite.emittedBundle low high ip index s (flow.facts i) c =
      NativePredicateWrite.sdmBundle low high ip index s c := by
  have facts := traceFacts trace
  exact NativePredicateWrite.bundle_matches _ _ _ _ _ _ _ encoding source (flow.soundAt s.data _ facts.2) facts.1

theorem rotatingWriteAtTrace (low high ip : Word) (index : BitVec 2)
    (s : Joined NativePredicateRead.RenameBase) (flow : IA64Tcg.Flow) (c : Context)
    (encoding : NativePredicateRotate.sdmEncoding low high index)
    (trace : Trace _ s
      (NativePredicateRotate.projected (FullDecodeImplementation.bundleMOV_PR_ROT_IMM low high ip index)) flow
      {c with stopAfter := FullDecodeImplementation.cStop (FullDecodeSpec.templateBits low) index}) :
    let i := NativePredicateRotate.projected
      (FullDecodeImplementation.bundleMOV_PR_ROT_IMM low high ip index)
    NativePredicateRotate.emittedBundle low high ip index s (flow.facts i) c =
      NativePredicateRotate.sdmBundle low high ip index s c := by
  have facts := traceFacts trace
  exact NativePredicateRotate.bundle_matches _ _ _ _ _ _ _ encoding (flow.soundAt s.data _ facts.2) facts.1

-- The endpoint carries both the BR file and CFM.rrb.pr. A trace can switch
-- between the two operand views without dropping state or established facts.
theorem mixedTraceBoundary {s : Joined RegisterFiles} {i : IA64Tcg.Slot}
    {flow next : IA64Tcg.Flow} {c : Context} {body : IA64Tcg.Outcome RegisterFiles}
    {after : IA64Tcg.State RegisterFiles} {bytes : BundleBytes}
    (trace : Trace RegisterFiles s i flow c)
    (effect : SourceEffect s.data i flow body next bytes c.stopAfter)
    (reaches : IA64Tcg.Reaches body after) :
    ∃ op : Transfer RegisterFiles,
      body = op.outcome s.data i ∧
      next = op.nextFlow flow i ∧
      IA64Tcg.Flow.Sound after next ∧
      emittedSlot s i body c = referenceSlot s i (op.outcome s.data i) c := by
  have entry := traceFacts trace
  obtain ⟨op, outcome, facts⟩ := sourceEffect_normalized effect entry.2
  have nextSound : IA64Tcg.Flow.Sound after next := by
    rw [outcome] at reaches
    rw [facts]
    exact transferFlow_sound _ _ _ _ _ entry.2 reaches
  exact ⟨op, outcome, facts, nextSound, (emittedSlot_eq _ _ _ _ entry.1).trans
    (congrArg (fun result => referenceSlot s i result c) outcome)⟩

structure TbCursor where
  firstPc : Word
  maxBundles : Nat
  bundles : Nat
  groupStart : Bool

def initialCursor (s : Joined α) (request : Nat) (deferred : Bool) : TbCursor :=
  ⟨cNativePc s.control, NativeTbGate.cMaxBundles request deferred, 1, s.control.groupStart⟩

def advanceCursor (cursor : TbCursor) (slot : IA64Slot.Slot) (stop : Bool) : TbCursor :=
  {cursor with
    bundles := if slot = .third then cursor.bundles + 1 else cursor.bundles
    groupStart := stop}

-- The inner IA-64 loop is per slot. Only the outer TCG loop increments the
-- count and tests page, exit and TCG buffer state after a complete bundle.
def cContinue (cursor : TbCursor) (ip : Word) (slot : IA64Slot.Slot)
    (suppression exitAfterBundle : Bool) (opCount : Nat) : Bool :=
  !suppression && (
    if slot = .third then
      NativeTbGate.cBundleLoop cursor.firstPc (ip + 16#64) exitAfterBundle opCount
        cursor.bundles cursor.maxBundles
    else true)

theorem cContinue_matches (cursor : TbCursor) (ip : Word) (slot : IA64Slot.Slot)
    (suppression exitAfterBundle : Bool) (opCount : Nat) :
    cContinue cursor ip slot suppression exitAfterBundle opCount = true ↔
      suppression = false ∧ (slot ≠ .third ∨
        (exitAfterBundle = false ∧
          ((ip + 16#64) >>> (12 : Nat)) = cursor.firstPc >>> (12 : Nat) ∧
          opCount < 4000 ∧ cursor.bundles < cursor.maxBundles)) := by
  have page : NativeTbGate.cSamePage cursor.firstPc (ip + 16#64) =
      (((ip + 16#64) >>> (12 : Nat)) == (cursor.firstPc >>> (12 : Nat))) := by
    generalize cursor.firstPc = first
    generalize ip + 16#64 = next
    unfold NativeTbGate.cSamePage NativeTbGate.pageBits
    apply Bool.eq_iff_iff.mpr
    simp only [beq_iff_eq]
    bv_decide
  cases slot <;> cases suppression <;> cases exitAfterBundle <;>
    simp [cContinue, NativeTbGate.cBundleLoop, NativeTbGate.cFooter, page, NativeTbGate.opLimit,
      Bool.and_eq_true, beq_iff_eq] <;> try omega

-- The fetched bytes are fixed per bundle for the translation being observed.
-- The ordinary TCG path supplies the footer's exit bit and emitted-op count.
inductive TbTrace (α : Type) (image : Word → BundleBytes) :
    Joined α → IA64Tcg.Slot → IA64Tcg.Flow → Context → TbCursor → Prop where
  | first (s : Joined α) (i : IA64Tcg.Slot) (deferred va pa stop : Bool) (request : Nat)
      (native : s.control.psr.getLsbD 34 = false)
      (pc : i.ip = cNativePc s.control)
      (ri : IA64Slot.SDM.ri s.control.psr = (realSlot i.ri).number) :
      TbTrace α image s i (firstFlow s deferred) (cFirstContext (cKeyFromState s deferred) va pa stop)
        (initialCursor s request deferred)
  | next {s t : Joined α} {i j : IA64Tcg.Slot} {flow next : IA64Tcg.Flow} {c : Context}
      {cursor : TbCursor} {body : IA64Tcg.Outcome α}
      (executed stop va pa stopNext exitAfterBundle : Bool) (opCount : Nat)
      (prior : TbTrace α image s i flow c cursor)
      (effect : SourceEffect s.data i flow body next (image i.ip) c.stopAfter)
      (continued : cContinue cursor i.ip (realSlot i.ri) c.trackSuppression exitAfterBundle opCount = true)
      (adjacent : IA64Slot.SDM.successor i.ip (realSlot i.ri) false =
        ⟨j.ip, (realSlot j.ri).number⟩)
      (retired : emittedSlot s i body c = .retirement t executed stop) :
      TbTrace α image t j next (following c i j va pa stopNext) (advanceCursor cursor (realSlot i.ri) c.stopAfter)

theorem tbTraceProjects {image : Word → BundleBytes} {s : Joined α}
    {i : IA64Tcg.Slot} {flow : IA64Tcg.Flow} {c : Context} {cursor : TbCursor}
    (observed : TbTrace α image s i flow c cursor) :
    Trace α s i flow c := by
  induction observed with
  | first s i deferred va pa stop request native pc ri =>
    exact .first s i deferred va pa stop native pc ri
  | next executed stop va pa stopNext exitAfterBundle opCount prior effect continued adjacent retired ih =>
    have suppression := ((cContinue_matches _ _ _ _ _ _).mp continued).1
    exact .next executed stop va pa stopNext ih effect suppression adjacent retired

theorem tbTraceFacts {image : Word → BundleBytes} {s : Joined α}
    {i : IA64Tcg.Slot} {flow : IA64Tcg.Flow} {c : Context} {cursor : TbCursor}
    (observed : TbTrace α image s i flow c cursor) :
    EntryFacts s i c ∧ IA64Tcg.Flow.Sound s.data flow :=
  traceFacts (tbTraceProjects observed)

theorem tbTraceCursor {image : Word → BundleBytes} {s : Joined α}
    {i : IA64Tcg.Slot} {flow : IA64Tcg.Flow} {c : Context} {cursor : TbCursor}
    (observed : TbTrace α image s i flow c cursor) :
    1 ≤ cursor.bundles ∧ (i.ip >>> (12 : Nat)) = cursor.firstPc >>> (12 : Nat) := by
  induction observed with
  | first s i deferred va pa stop request native pc ri =>
    simp [initialCursor, pc]
  | @next s t i j flow next c cursor body executed stop va pa stopNext exitAfterBundle opCount
      prior effect continued adjacent retired ih =>
    have edge := congrArg IA64Slot.Address.bundle adjacent
    obtain ⟨_, guard⟩ := (cContinue_matches _ _ _ _ _ _).mp continued
    cases selected : realSlot i.ri with
    | first =>
      have ip : j.ip = i.ip := by simpa [selected, IA64Slot.SDM.successor] using edge.symm
      simpa [advanceCursor, selected, ip] using ih
    | second =>
      have ip : j.ip = i.ip := by simpa [selected, IA64Slot.SDM.successor] using edge.symm
      simpa [advanceCursor, selected, ip] using ih
    | third =>
      have ip : j.ip = i.ip + 16#64 := by simpa [selected, IA64Slot.SDM.successor] using edge.symm
      have page : ((i.ip + 16#64) >>> (12 : Nat)) = cursor.firstPc >>> (12 : Nat) := by
        rcases guard with other | footer
        · exact False.elim (other selected)
        · exact footer.2.1
      simp [advanceCursor, selected, ip, page]

theorem tbTraceBoundary {image : Word → BundleBytes} {s t : Joined RegisterFiles}
    {i j : IA64Tcg.Slot} {flow next : IA64Tcg.Flow} {c : Context} {cursor : TbCursor}
    {body : IA64Tcg.Outcome RegisterFiles}
    (executed stop va pa stopNext exitAfterBundle : Bool) (opCount : Nat)
    (observed : TbTrace RegisterFiles image s i flow c cursor)
    (effect : SourceEffect s.data i flow body next (image i.ip) c.stopAfter)
    (continued : cContinue cursor i.ip (realSlot i.ri) c.trackSuppression exitAfterBundle opCount = true)
    (adjacent : IA64Slot.SDM.successor i.ip (realSlot i.ri) false = ⟨j.ip, (realSlot j.ri).number⟩)
    (retired : emittedSlot s i body c = .retirement t executed stop) :
    (∃ op : Transfer RegisterFiles, body = op.outcome s.data i ∧ next = op.nextFlow flow i ∧
      referenceSlot s i (op.outcome s.data i) c = .retirement t executed stop) ∧
    TbTrace RegisterFiles image t j next (following c i j va pa stopNext)
      (advanceCursor cursor (realSlot i.ri) c.stopAfter) ∧
    EntryFacts t j (following c i j va pa stopNext) ∧ IA64Tcg.Flow.Sound t.data next := by
  have entry := tbTraceFacts observed
  obtain ⟨op, evaluated, facts⟩ := sourceEffect_normalized effect entry.2
  have same := (emittedSlot_eq s i body c entry.1).symm.trans retired
  rw [evaluated] at same
  have successor := TbTrace.next executed stop va pa stopNext exitAfterBundle opCount
    observed effect continued adjacent retired
  exact ⟨⟨op, evaluated, facts, same⟩, successor, tbTraceFacts successor⟩

end NativeRegisterLifecycle
