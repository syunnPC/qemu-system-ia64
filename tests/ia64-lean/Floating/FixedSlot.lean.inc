/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.FixedRound

def cConversionEntry (predicates : Predicates) : XmaContext :=
  ⟨predicates, 0, 1, 0, false, 0, false⟩

theorem conversionTbFacts (predicates : Predicates) (state : FpWriteState) :
    XmaEntryFacts (cConversionEntry predicates) state := by
  refine ⟨?_, ?_, ?_, ?_⟩
  · intro q known
    have empty : (0#64).getLsbD q.toNat = false := by simp
    rw [show (cConversionEntry predicates).knownZero = 0#64 from rfl, empty] at known
    contradiction
  · intro q known
    change (1#64).getLsbD q.toNat = true at known
    have bitZero := (Nat.testBit_one_eq_true_iff_self_eq_zero (i := q.toNat)).mp known
    have qZero : q = 0#6 := BitVec.eq_of_toNat_eq bitZero
    simp [cConversionEntry, readPredicate, qZero]
  · intro known
    simp [cConversionEntry] at known
  · intro known
    simp [cConversionEntry] at known

def cOrdinaryConversionRestart (keySlot : Word) (ic debug ss virtualAddress va pa : Bool)
    (before : IA64Slot.State) (afterPsr bundle : Word) (slot : IA64Slot.Slot) :
    Option IA64Slot.State :=
  let (issued, _) := (IA64Slot.emitRI (some keySlot) slot.number).run before
  let address : IA64Slot.Address := ⟨bundle, slot.number⟩
  if !(IA64Slot.emitDebug false debug address |>.run issued |>.2).isEmpty then none
  else
    let post := { issued with psr := afterPsr }
    let (noted, _) := (IA64Slot.emitSuccess (some ic) true false bundle).run post
    let (_, events) := (IA64Slot.emitNative noted false false ss virtualAddress va pa
      bundle slot false).run noted
    if events.isEmpty then
      some ((IA64Slot.emitAdvance (some slot.number) bundle slot false).run noted).1
    else none

theorem conversionOrdinaryRestart (before : IA64Slot.State) (afterPsr bundle : Word)
    (slot : IA64Slot.Slot) (ic virtualAddress va pa : Bool)
    (pc : before.ip = bundle)
    (ri : IA64Slot.SDM.ri before.psr = slot.number)
    (postRi : IA64Slot.SDM.ri afterPsr = slot.number)
    (db : IA64Slot.SDM.instructionDebug before.psr = false)
    (collect : IA64Slot.SDM.collecting afterPsr = ic)
    (implemented : (if virtualAddress then va else pa) = true) :
    let post := { before with psr := afterPsr }
    cOrdinaryConversionRestart slot.number ic false false virtualAddress va pa before
      afterPsr bundle slot =
      some (IA64Slot.SDM.restart
        {post with lastSuccess := IA64Slot.SDM.success post bundle} bundle slot false) := by
  let post := { before with psr := afterPsr }
  have beforeSound : IA64Slot.RISound before (some slot.number) := by
    intro n h
    exact ri.trans (Option.some.inj h)
  have bound : slot.number < 4 := by cases slot <;> decide
  have enter := IA64Slot.emittedRI before (some slot.number) slot.number beforeSound bound
  rw [← IA64Slot.riUnchanged before.psr slot.number ri] at enter
  have debug := IA64Slot.emittedDebug before false false ⟨bundle, slot.number⟩ (fun _ => db.symm)
  rw [db] at debug
  have records : ∀ value, some ic = some value → IA64Slot.SDM.collecting post.psr = value :=
    fun _ h => collect.trans (Option.some.inj h)
  have note := IA64Slot.emittedSuccess post (some ic) true false bundle records
    (fun impossible _ => by contradiction)
  let noted := {post with lastSuccess := IA64Slot.SDM.success post bundle}
  have trap := IA64Slot.emittedNative noted noted false false false virtualAddress va pa bundle slot false rfl
  have advSound : IA64Slot.RISound noted (some slot.number) := by
    intro n h
    exact postRi.trans (Option.some.inj h)
  have advance := IA64Slot.emittedAdvance noted (some slot.number) bundle slot false advSound pc
  unfold cOrdinaryConversionRestart
  rw [enter]
  dsimp only
  rw [debug]
  simp only [Bool.false_eq_true, if_false, List.isEmpty_nil, Bool.not_true]
  change (let (saved, _) := (IA64Slot.emitSuccess (some ic) true false bundle).run post
    let (_, events) := (IA64Slot.emitNative saved false false false virtualAddress va pa
      bundle slot false).run saved
    if events.isEmpty then some ((IA64Slot.emitAdvance (some slot.number) bundle slot false).run saved).1
    else none) = _
  rw [note]
  simp only [Bool.false_and, Bool.false_eq_true, if_false]
  change (if ((IA64Slot.emitNative noted false false false virtualAddress va pa
      bundle slot false).run noted).2.isEmpty then
      some ((IA64Slot.emitAdvance (some slot.number) bundle slot false).run noted).1 else none) = _
  rw [trap, implemented]
  simp only [Bool.not_true, Bool.or_self, Bool.false_eq_true, if_false,
    List.isEmpty_nil, if_true, advance]
  rfl

end IA64.Floating.FixedRound

namespace IA64.Floating.FixedRound

private theorem fpMarkPreservesRestart (psr : Word) (dest : BitVec 7) :
    IA64Slot.SDM.ri (markFpModified dest psr) = IA64Slot.SDM.ri psr ∧
    IA64Slot.SDM.collecting (markFpModified dest psr) = IA64Slot.SDM.collecting psr := by
  simp only [markFpModified, fpModifiedBit, IA64Slot.SDM.ri, IA64Slot.SDM.collecting]
  bv_decide

theorem fxOrdinaryPsr (op : FxOperands) (raw : FullDecodeSpec.Slot) (ip : Word)
    (slot : BitVec 2) (pr : Predicates) (state : FpWriteState) (fpsr : Word) (unsigned : Bool)
    (committed : Committed) (executed : Bool)
    (completed : fxStep op raw ip slot pr state fpsr unsigned =
      some (.normal committed executed)) :
    committed.1.psr = if executed then markFpModified op.dest state.psr else state.psr := by
  unfold fxStep at completed
  cases admission : prepareF2 pr state.psr (fxAdmissionRecord op raw ip slot)
  · rw [admission] at completed
    cases completed
    rfl
  · rw [admission] at completed
    cases completed
  · rw [admission, fxCommit] at completed
    generalize staged : fxFlaggedValue (state.fr op.src) fpsr op.sf
      (op.immediate.getLsbD 1) unsigned = product at completed
    obtain ⟨value, pending⟩ := product
    cases status : commitFpsr fpsr op.sf pending
    · simp only [status, Option.map_none] at completed
      contradiction
    · simp only [status, Option.map_some] at completed
      cases completed
      rfl

structure ConversionRetired where
  result : Committed
  control : IA64Slot.State
  executed : Bool

def cFinishConversion (outcome : Option FxCompletion) (before : IA64Slot.State)
    (bundle : Word) (slot : IA64Slot.Slot) (va pa : Bool) : Option ConversionRetired :=
  if before.psr.getLsbD 34 || (before.psr &&& (0x28e000000000 : Word)) != 0 then none
  else match outcome with
  | some (.normal committed executed) =>
    (cOrdinaryConversionRestart slot.number (IA64Slot.SDM.collecting before.psr)
      (IA64Slot.SDM.instructionDebug before.psr) (before.psr.getLsbD 40) (before.psr.getLsbD 36)
      va pa before committed.1.psr bundle slot).map fun control =>
        ⟨committed, control, executed⟩
  | _ => none

def sdmFinishedConversion (before : IA64Slot.State) (bundle : Word) (slot : IA64Slot.Slot)
    (committed : Committed) (executed : Bool) : ConversionRetired :=
  let post := {before with psr := committed.1.psr}
  ⟨committed, IA64Slot.SDM.restart {post with lastSuccess := IA64Slot.SDM.success post bundle}
    bundle slot false, executed⟩

private theorem conversionFinishExact (before : IA64Slot.State) (bundle : Word) (slot : IA64Slot.Slot)
    (va pa : Bool) (dest : BitVec 7) (committed : Committed) (executed : Bool)
    (pc : before.ip = bundle) (ri : IA64Slot.SDM.ri before.psr = slot.number)
    (native : before.psr.getLsbD 34 = false)
    (untracked : before.psr &&& (0x28e000000000 : Word) = 0)
    (db : IA64Slot.SDM.instructionDebug before.psr = false) (step : before.psr.getLsbD 40 = false)
    (implemented : (if before.psr.getLsbD 36 then va else pa) = true)
    (marked : committed.1.psr = if executed then markFpModified dest before.psr else before.psr) :
    cFinishConversion (some (.normal committed executed)) before bundle slot va pa =
      some (sdmFinishedConversion before bundle slot committed executed) := by
  have flags : (IA64Slot.SDM.ri committed.1.psr = IA64Slot.SDM.ri before.psr) ∧
      IA64Slot.SDM.collecting committed.1.psr = IA64Slot.SDM.collecting before.psr := by
    rw [marked]
    cases executed
    · exact ⟨rfl, rfl⟩
    · exact fpMarkPreservesRestart before.psr dest
  unfold cFinishConversion
  simp only [native, untracked, bne_self_eq_false, Bool.or_self, Bool.false_eq_true, if_false]
  rw [db, step, conversionOrdinaryRestart before committed.1.psr bundle slot
    (IA64Slot.SDM.collecting before.psr) (before.psr.getLsbD 36) va pa pc ri
    (flags.1.trans ri) db flags.2 implemented]
  rfl

def conversionSlot (index : BitVec 2) : IA64Slot.Slot :=
  if index = 0#2 then .first else if index = 1#2 then .second else .third

theorem conversionSlotNumber (index : BitVec 2) (valid : index < 3) :
    (conversionSlot index).number = index.setWidth 64 := by
  have casesIndex : index = 0#2 ∨ index = 1#2 ∨ index = 2#2 := by bv_decide
  rcases casesIndex with first | second | third <;> subst index <;> rfl

theorem f10BundleOrdinaryRetires (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (read : BitVec 7 → Source) (predicates : Predicates) (state : FpWriteState) (fpsr : Word)
    (before : IA64Slot.State) (va pa : Bool)
    (committed : Committed) (executed : Bool)
    (encoded : f10Encoding unsigned low high index) (reserved : fpsr.getLsbD 12 = false)
    (pc : before.ip = ip) (coherent : state.psr = before.psr)
    (ri : IA64Slot.SDM.ri before.psr = index.setWidth 64)
    (native : before.psr.getLsbD 34 = false)
    (untracked : before.psr &&& (0x28e000000000 : Word) = 0)
    (db : IA64Slot.SDM.instructionDebug before.psr = false) (step : before.psr.getLsbD 40 = false)
    (implemented : (if before.psr.getLsbD 36 then va else pa) = true) :
    let raw := FullDecodeSpec.slotBits low high index
    let op := fxOperands raw
    let slot := conversionSlot index
    (prepareF2 predicates state.psr (fxAdmissionRecord op raw ip index) = .dispatch →
      canonicalSource (read op.src) ∧ sourceValue (read op.src) = state.fr op.src) →
    fxStep op raw ip index predicates state fpsr unsigned = some (.normal committed executed) →
    cFinishConversion
      (cFxBundleCommit unsigned low high ip index (cConversionEntry predicates) read state fpsr)
      before ip slot va pa =
      some (sdmFinishedConversion before ip slot committed executed) := by
  intro raw op slot source completed
  have agree := f10BundleCommitExact unsigned low high ip index (cConversionEntry predicates)
    read state fpsr encoded (conversionTbFacts predicates state) reserved source
  change cFxBundleCommit unsigned low high ip index (cConversionEntry predicates) read state fpsr =
    fxStep op raw ip index predicates state fpsr unsigned at agree
  rw [agree, completed]
  have marked := fxOrdinaryPsr op raw ip index predicates state fpsr unsigned committed executed completed
  rw [coherent] at marked
  have selected : IA64Slot.SDM.ri before.psr = slot.number :=
    ri.trans (conversionSlotNumber index encoded.2.1).symm
  exact conversionFinishExact before ip slot va pa op.dest committed executed pc selected
    native untracked db step implemented marked

end IA64.Floating.FixedRound

namespace IA64.Floating.FixedRound

theorem xfOrdinaryPsr (raw : FullDecodeSpec.Slot) (ip : Word) (index : BitVec 2)
    (pr : Predicates) (state : FpWriteState) (fpsr : Word) (committed : Committed)
    (executed : Bool) (finished : xfCommitRefines raw ip index pr state fpsr
      (.normal committed executed)) :
    committed.2 = fpsr ∧ committed.1.psr =
      if executed then markFpModified (raw.extractLsb' 6 7) state.psr else state.psr := by
  unfold xfCommitRefines at finished
  dsimp only at finished
  split at finished
  · cases finished
    exact ⟨rfl, rfl⟩
  · contradiction
  · obtain ⟨result, same, _, _, marked, _⟩ := finished
    cases same
    exact ⟨rfl, marked⟩

theorem f11BundleOrdinaryRetires (low high ip : Word) (index : BitVec 2)
    (read : BitVec 7 → Source) (predicates : Predicates) (state : FpWriteState) (fpsr : Word)
    (before : IA64Slot.State) (va pa : Bool) (committed : Committed) (executed : Bool)
    (encoded : f11Encoding low high index)
    (pc : before.ip = ip) (coherent : state.psr = before.psr)
    (ri : IA64Slot.SDM.ri before.psr = index.setWidth 64)
    (native : before.psr.getLsbD 34 = false)
    (untracked : before.psr &&& (0x28e000000000 : Word) = 0)
    (db : IA64Slot.SDM.instructionDebug before.psr = false) (step : before.psr.getLsbD 40 = false)
    (implemented : (if before.psr.getLsbD 36 then va else pa) = true) :
    let raw := FullDecodeSpec.slotBits low high index
    let dest := raw.extractLsb' 6 7
    let src := raw.extractLsb' 13 7
    let slot := conversionSlot index
    (prepareF2 predicates state.psr
      (conversionAdmissionRecord dest src (raw.extractLsb' 0 6) raw ip index) = .dispatch →
      canonicalSource (read src) ∧ sourceValue (read src) = state.fr src) →
    cXfBundleCommit low high ip index (cConversionEntry predicates) read state fpsr =
      .normal committed executed →
    committed.2 = fpsr ∧
    cFinishConversion
      (some (cXfBundleCommit low high ip index (cConversionEntry predicates) read state fpsr))
      before ip slot va pa =
      some (sdmFinishedConversion before ip slot committed executed) := by
  intro raw dest src slot source completed
  have agree := f11BundleCommitExact low high ip index (cConversionEntry predicates)
    read state fpsr encoded (conversionTbFacts predicates state) source
  rw [completed] at agree
  obtain ⟨unchanged, marked⟩ := xfOrdinaryPsr raw ip index predicates state fpsr committed executed agree
  rw [coherent] at marked
  have selected : IA64Slot.SDM.ri before.psr = slot.number :=
    ri.trans (conversionSlotNumber index encoded.2.1).symm
  rw [completed]
  exact ⟨unchanged, conversionFinishExact before ip slot va pa dest committed executed pc selected
    native untracked db step implemented marked⟩

end IA64.Floating.FixedRound

namespace IA64.Floating.FixedRound

def f10ConversionPaths := And.intro f10DataAndCommit f10BundleOrdinaryRetires
def f11ConversionPaths := And.intro f11DataAndCommit f11BundleOrdinaryRetires

end IA64.Floating.FixedRound
