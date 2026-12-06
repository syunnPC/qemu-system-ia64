/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.FixedRound

-- Vol. 1 §5.2 and Figure 5-11. TD in SF0 is reserved, while TD in an
-- alternate field masks all six exceptions for operations using that field.
def exceptionMask (fpsr : Word) (sf : BitVec 2) : BitVec 6 :=
  if sf != 0 && fpsr.getLsbD (12 + 13 * sf.toNat) then 0x3f else fpsr.extractLsb' 0 6

def commitFpsr (fpsr : Word) (sf : BitVec 2) (flags : BitVec 6) : Option Word :=
  if flags &&& ~~~(exceptionMask fpsr sf) = 0 then
    some (fpsr ||| (flags.zeroExtend 64 <<< (13 + 13*sf.toNat)))
  else none

theorem fxExceptionMask (fpsr : Word) (sf : BitVec 2) (reserved : fpsr.getLsbD 12 = false) :
    cFxExceptionMask fpsr sf = exceptionMask fpsr sf := by
  have selected :
      (((fpsr >>> (6 + 13*sf.toNat)) &&& 127).getLsbD 6) =
        fpsr.getLsbD (12 + 13*sf.toNat) := by
    simp only [BitVec.getLsbD_and, BitVec.getLsbD_ushiftRight]
    change (fpsr.getLsbD ((6 + 13*sf.toNat) + 6) && true) = _
    simp only [Bool.and_true]
    congr 1 <;> omega
  have low : (fpsr &&& 63).setWidth 6 = fpsr.extractLsb' 0 6 := by bv_decide
  simp only [cFxExceptionMask, exceptionMask, selected, low]
  by_cases field : sf = 0
  · subst sf
    change (if fpsr.getLsbD 12 then 63 else fpsr.extractLsb' 0 6) = fpsr.extractLsb' 0 6
    simp only [reserved, Bool.false_eq_true, if_false]
  · have typed : sf ≠ 0#2 := field
    have nz : (sf != (0 : BitVec 2)) = true := by simp [bne, beq_iff_eq, typed]
    simp only [nz, Bool.true_and]

theorem fxStatusCommit (fpsr : Word) (sf : BitVec 2) (flags : BitVec 6)
    (reserved : fpsr.getLsbD 12 = false) :
    cFxStatusCommit fpsr sf flags = commitFpsr fpsr sf flags := by
  unfold cFxStatusCommit commitFpsr
  rw [fxExceptionMask _ _ reserved]
  rw [show 6 + 13 * sf.toNat + 7 = 13 + 13 * sf.toNat by omega]

def cFxDenormal (value : Register) : Bool :=
  if exponent value = (131071 : BitVec 17) then false
  else if exponent value = (0 : BitVec 17) then decide (significand value ≠ (0 : Word))
  else !(significand value).getLsbD 63

theorem fxDenormal (value : Register) (notNat : value ≠ natVal) :
    cFxDenormal value = decide (classify value = .unnormalized) := by
  simp only [cFxDenormal, classify, notNat, if_false]
  by_cases zero : exponent value = (0 : BitVec 17)
  · have notSpecial : exponent value ≠ (131071 : BitVec 17) := by rw [zero]; decide
    rw [if_neg notSpecial, if_pos zero, if_pos zero]
    by_cases empty : significand value = (0 : Word) <;> simp [empty]
  · by_cases special : exponent value = (131071 : BitVec 17)
    · simp only [zero, special, show (131071 : BitVec 17) ≠ 0 by decide, if_false, if_true]
      cases topBit : (significand value).getLsbD 63 <;>
        cases nextBit : ((significand value).extractLsb' 0 63).getLsbD 62 <;>
        by_cases fractionZero : ((significand value).extractLsb' 0 63) = (0 : BitVec 63) <;>
        simp only [topBit, nextBit, fractionZero, Bool.false_eq_true, Bool.true_eq_false, if_true, if_false] <;>
        decide
    · simp only [zero, special, if_false]
      cases (significand value).getLsbD 63 <;> decide

def cFxFlaggedValue (source : Source) (fpsr : Word) (sf immediate : BitVec 2)
    (unsigned : Bool) : Register × BitVec 6 :=
  if cIsNaT source then (cSpillResult (cSpill cNatRegister), 0)
  else match cFxNumericValue source fpsr sf immediate unsigned with
  | none => (cIntegerRegister cFxIndefinite, 1)
  | some (value, inexact, _) =>
    (value, (if cFxDenormal (fill (cReadSpill source)) then 2 else 0) ||| (if inexact then 32 else 0))

def fxFlaggedValue (value : Register) (fpsr : Word) (sf : BitVec 2)
    (truncate unsigned : Bool) : Register × BitVec 6 :=
  if value = natVal then (natVal, 0)
  else match fxNumericValue value fpsr sf truncate unsigned with
  | none => (integerRegister (1 <<< (63 : Nat)), 1)
  | some (valueOut, inexact, _) =>
    (valueOut, (if classify value = .unnormalized then 2 else 0) ||| (if inexact then 32 else 0))

theorem fxFlaggedValueExact (source : Source) (canonical : canonicalSource source)
    (fpsr : Word) (sf immediate : BitVec 2) (unsigned : Bool) :
    cFxFlaggedValue source fpsr sf immediate unsigned =
      fxFlaggedValue (sourceValue source) fpsr sf (immediate.getLsbD 1) unsigned := by
  simp only [cFxFlaggedValue, fxFlaggedValue, cIsNaT_matches _ canonical]
  split
  · rw [cSpillResult_matches, cNaT_matches, spillBits, fillSpill]
  · rename_i notNat
    rw [fxNumericHelperExact _ canonical, cReadSpill_matches, fillSpill, fxDenormal _ notNat]
    split
    · rw [cInteger_matches]
      rfl
    · simp only [decide_eq_true_eq]

abbrev Committed := FpWriteState × Word

def cFxCommit (source : Source) (state : FpWriteState) (dest : BitVec 7)
    (fpsr : Word) (sf immediate : BitVec 2) (unsigned : Bool) : Option Committed :=
  let (value, flags) := cFxFlaggedValue source fpsr sf immediate unsigned
  (cFxStatusCommit fpsr sf flags).map fun status =>
    (cProjectedWrite state dest value false 0 false, status)

def fxCommit (input : Register) (state : FpWriteState) (dest : BitVec 7)
    (fpsr : Word) (sf : BitVec 2) (truncate unsigned : Bool) : Option Committed :=
  let (value, flags) := fxFlaggedValue input fpsr sf truncate unsigned
  (commitFpsr fpsr sf flags).map fun status =>
    (⟨fun index => if index = dest then value else state.fr index,
      markFpModified dest state.psr, state.live || decide (32 ≤ dest)⟩, status)

theorem fxCommitExact (source : Source) (canonical : canonicalSource source)
    (state : FpWriteState) (dest : BitVec 7) (writable : 1 < dest)
    (fpsr : Word) (sf immediate : BitVec 2) (unsigned : Bool) (reserved : fpsr.getLsbD 12 = false) :
    cFxCommit source state dest fpsr sf immediate unsigned =
      fxCommit (sourceValue source) state dest fpsr sf (immediate.getLsbD 1) unsigned := by
  unfold cFxCommit fxCommit
  rw [fxFlaggedValueExact source canonical]
  generalize fxFlaggedValue (sourceValue source) fpsr sf (immediate.getLsbD 1) unsigned = observed
  obtain ⟨value, flags⟩ := observed
  dsimp only
  rw [fxStatusCommit _ _ _ reserved]
  have valid : ¬ dest ≤ 1 := by bv_decide
  simp only [cProjectedWrite, if_neg valid, Bool.false_eq_true, if_false, helperMark_matches]

end IA64.Floating.FixedRound

namespace IA64.Floating.FixedRound

def conversionAdmissionRecord (dest src : BitVec 7) (qp : BitVec 6)
    (raw : FullDecodeSpec.Slot) (ip : Word) (slot : BitVec 2) : XmaInstruction :=
  ⟨⟨dest, src, 0, 0⟩, qp, raw, ip, slot⟩

def fxAdmissionRecord (op : FxOperands) (raw : FullDecodeSpec.Slot)
    (ip : Word) (slot : BitVec 2) : XmaInstruction :=
  conversionAdmissionRecord op.dest op.src op.qp raw ip slot

inductive FxCompletion where
  | normal (committed : Committed) (qualified : Bool)
  | frontFault (request : XmaFaultRequest) (before : Committed)

def cFxStep (op : FxOperands) (raw : FullDecodeSpec.Slot) (ip : Word) (slot : BitVec 2)
    (context : XmaContext) (read : BitVec 7 → Source) (state : FpWriteState)
    (fpsr : Word) (unsigned : Bool) : Option FxCompletion :=
  match cPrepareF2 context state.psr (fxAdmissionRecord op raw ip slot) with
  | .nullified => some (.normal (state, fpsr) false)
  | .fault request => some (.frontFault request (state, fpsr))
  | .dispatch => (cFxCommit (read op.src) state op.dest fpsr op.sf op.immediate unsigned).map
      fun committed => .normal committed true

def fxStep (op : FxOperands) (raw : FullDecodeSpec.Slot) (ip : Word) (slot : BitVec 2)
    (predicates : Predicates) (state : FpWriteState) (fpsr : Word)
    (unsigned : Bool) : Option FxCompletion :=
  match prepareF2 predicates state.psr (fxAdmissionRecord op raw ip slot) with
  | .nullified => some (.normal (state, fpsr) false)
  | .fault request => some (.frontFault request (state, fpsr))
  | .dispatch => (fxCommit (state.fr op.src) state op.dest fpsr op.sf
      (op.immediate.getLsbD 1) unsigned).map fun committed => .normal committed true

def cFxBundleCommit (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (context : XmaContext) (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word) :
    Option FxCompletion :=
  cFxStep (cFxOperands (f10Wire unsigned low high ip index))
    (FullDecodeSpec.slotBits low high index) ip index context read state fpsr unsigned

theorem f10BundleCommitExact (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (context : XmaContext) (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word)
    (encoded : f10Encoding unsigned low high index) (entry : XmaEntryFacts context state)
    (reserved : fpsr.getLsbD 12 = false) :
    let raw := FullDecodeSpec.slotBits low high index
    let op := fxOperands raw
    (prepareF2 context.predicates state.psr (fxAdmissionRecord op raw ip index) = .dispatch →
      canonicalSource (read op.src) ∧ sourceValue (read op.src) = state.fr op.src) →
    cFxBundleCommit unsigned low high ip index context read state fpsr =
      fxStep op raw ip index context.predicates state fpsr unsigned := by
  intro raw op views
  unfold cFxBundleCommit
  rw [f10DecodeOperands unsigned low high ip index encoded]
  change cFxStep op raw ip index context read state fpsr unsigned = _
  unfold cFxStep fxStep
  rw [f2Admission context state _ entry]
  cases admission : prepareF2 context.predicates state.psr (fxAdmissionRecord op raw ip index)
  · rfl
  · rfl
  · obtain ⟨canonical, view⟩ := views admission
    have writable : 1 < op.dest := f2Writable _ _ _ admission
    rw [fxCommitExact _ canonical _ _ writable _ _ _ _ reserved, view]

def f10DataAndCommit := And.intro f10BundleNumericExact f10BundleCommitExact

end IA64.Floating.FixedRound

namespace IA64.Floating.FixedRound
open FullDecodeImplementation

private theorem packedF11Qualifier (unit : BitVec 32) (bits : BitVec 64) (ip : Word)
    (index : BitVec 8) (qp : BitVec 6) (d a b : BitVec 8) (tail : BitVec 194) :
    (1#1 ++ unit ++ bits ++ ip ++ index ++ qp.zeroExtend 8 ++ d ++ a ++ b ++ tail).extractLsb' 218 6 = qp := by
  bv_decide

private theorem f11RecordQualifier (unit : FullDecodeSpec.UnitCode) (raw : FullDecodeSpec.Slot)
    (ip : Word) (index : BitVec 2) :
    (FullDecodeSpec.aRecord .f11 unit raw ip (index.zeroExtend 8)).extractLsb' 218 6 =
      raw.extractLsb' 0 6 :=
  packedF11Qualifier (unit.zeroExtend 32) (raw.zeroExtend 64) ip (index.zeroExtend 8)
    (raw.extractLsb' 0 6) (FullDecodeSpec.aR1 .f11 raw) (FullDecodeSpec.aR2 .f11 raw)
    (FullDecodeSpec.aR3 .f11 raw) (FullDecodeSpec.aRecordTail .f11 raw)

theorem f11DecodeQualifier (low high ip : Word) (index : BitVec 2)
    (encoded : f11Encoding low high index) :
    (bundleFCVT_XF low high ip index).extractLsb' 218 6 =
      (FullDecodeSpec.slotBits low high index).extractLsb' 0 6 := by
  rw [(FCVT_XF_complete low high ip index).1]
  obtain ⟨valid, bounded, unit, fields⟩ := encoded
  simp only [FullDecodeSpec.aBundle, FullDecodeSpec.aOpcode,
    if_pos (And.intro valid bounded), if_pos (And.intro unit fields), f11RecordQualifier]

def cXfBundleCommit (low high ip : Word) (index : BitVec 2) (context : XmaContext)
    (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word) : FxCompletion :=
  let wire := bundleFCVT_XF low high ip index
  let (dest, src) := cFixedExtendedDecodedArgs wire
  let op := conversionAdmissionRecord dest src (wire.extractLsb' 218 6)
    (FullDecodeSpec.slotBits low high index) ip index
  match cPrepareF2 context state.psr op with
  | .nullified => .normal (state, fpsr) false
  | .fault request => .frontFault request (state, fpsr)
  | .dispatch => .normal (cFixedExtendedWrite read state dest src, fpsr) true

def xfCommitRefines (raw : FullDecodeSpec.Slot) (ip : Word) (index : BitVec 2)
    (predicates : Predicates) (state : FpWriteState) (fpsr : Word) (execution : FxCompletion) : Prop :=
  let dest := raw.extractLsb' 6 7
  let src := raw.extractLsb' 13 7
  let op := conversionAdmissionRecord dest src (raw.extractLsb' 0 6) raw ip index
  match prepareF2 predicates state.psr op with
  | .nullified => execution = .normal (state, fpsr) false
  | .fault request => execution = .frontFault request (state, fpsr)
  | .dispatch => ∃ result, execution = .normal (result, fpsr) true ∧
      fixedExtendedResult (state.fr src) (result.fr dest) ∧
      (∀ reg, reg ≠ dest → result.fr reg = state.fr reg) ∧
      result.psr = markFpModified dest state.psr ∧
      result.live = (state.live || decide (32 ≤ dest))

theorem f11BundleCommitExact (low high ip : Word) (index : BitVec 2) (context : XmaContext)
    (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word)
    (encoded : f11Encoding low high index) (entry : XmaEntryFacts context state) :
    let raw := FullDecodeSpec.slotBits low high index
    let dest := raw.extractLsb' 6 7
    let src := raw.extractLsb' 13 7
    (prepareF2 context.predicates state.psr
      (conversionAdmissionRecord dest src (raw.extractLsb' 0 6) raw ip index) = .dispatch →
      canonicalSource (read src) ∧ sourceValue (read src) = state.fr src) →
    xfCommitRefines raw ip index context.predicates state fpsr
      (cXfBundleCommit low high ip index context read state fpsr) := by
  intro raw dest src views
  unfold cXfBundleCommit
  dsimp only
  rw [fcvtXfDecodedArgs low high ip index encoded, f11DecodeQualifier low high ip index encoded]
  let op := conversionAdmissionRecord dest src (raw.extractLsb' 0 6) raw ip index
  change xfCommitRefines raw ip index context.predicates state fpsr
    (match cPrepareF2 context state.psr op with
      | .nullified => .normal (state, fpsr) false
      | .fault request => .frontFault request (state, fpsr)
      | .dispatch => .normal (cFixedExtendedWrite read state dest src, fpsr) true)
  rw [f2Admission context state op entry]
  unfold xfCommitRefines
  dsimp only
  rw [show conversionAdmissionRecord (raw.extractLsb' 6 7) (raw.extractLsb' 13 7)
    (raw.extractLsb' 0 6) raw ip index = op from rfl]
  cases admission : prepareF2 context.predicates state.psr op
  · rfl
  · rfl
  · obtain ⟨canonical, view⟩ := views admission
    have writable : 1 < dest := f2Writable _ _ _ admission
    obtain ⟨value, unaffected, psr, live⟩ := fcvtXfWrite read state dest src canonical view writable
    exact ⟨_, rfl, value, unaffected, psr, live⟩

def f11DataAndCommit := And.intro fcvtXfBundleExact f11BundleCommitExact

end IA64.Floating.FixedRound
