/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64.Floating.FixedRound

-- Vol. 1 Figures 5-11 and 5-12. Scalar FCVT.FX contributes only
-- Invalid, Denormal and Inexact to these projections.
def sdmFxFinalize (fpsr : Word) (sf : BitVec 2) (flags : BitVec 6) (away : Bool) : FxFinalize :=
  let disabled := exceptionMask fpsr sf
  let invalid := flags.getLsbD 0 && !disabled.getLsbD 0
  let denormal := flags.getLsbD 1 && !disabled.getLsbD 1
  let inexact := flags.getLsbD 5 && !disabled.getLsbD 5
  if invalid || denormal then .beforeWrite ((if invalid then 1 else 0) + (if denormal then 2 else 0))
  else
    let status := fpsr ||| (flags.zeroExtend 64 <<< (13 + 13 * sf.toNat))
    if inexact then .afterWrite status (if away then 0x6001 else 0x2001) else .returned status

theorem fxFinalizeMatches (fpsr : Word) (sf : BitVec 2) (flags : BitVec 6) (away : Bool)
    (reserved : fpsr.getLsbD 12 = false) (scalar : flags &&& 0x23#6 = flags) :
    cFxFinalize fpsr sf flags away = sdmFxFinalize fpsr sf flags away := by
  unfold cFxFinalize sdmFxFinalize
  rw [fxExceptionMask _ _ reserved]
  rw [show 6 + 13 * sf.toNat + 7 = 13 + 13 * sf.toNat by omega]
  generalize fpsr ||| (flags.zeroExtend 64 <<< (13 + 13 * sf.toNat)) = sticky
  generalize exceptionMask fpsr sf = disabled
  have fault :
      (flags &&& ~~~disabled &&& 7#6 ≠ 0) =
        ((flags.getLsbD 0 && !disabled.getLsbD 0 ||
          flags.getLsbD 1 && !disabled.getLsbD 1) = true) := by bv_decide
  have code : (flags &&& ~~~disabled &&& 7#6).zeroExtend 16 =
      (if flags.getLsbD 0 && !disabled.getLsbD 0 then 1 else 0) +
      (if flags.getLsbD 1 && !disabled.getLsbD 1 then 2 else 0) := by bv_decide
  have trap : (flags &&& ~~~disabled &&& 0x38#6 ≠ 0) =
      ((flags.getLsbD 5 && !disabled.getLsbD 5) = true) := by bv_decide
  have isr (enabled : (flags.getLsbD 5 && !disabled.getLsbD 5) = true) :
      (((flags &&& ~~~disabled &&& 0x38#6).zeroExtend 16 <<< (8 : Nat)) ||| 1 |||
        (if away then 0x4000 else 0)) = (if away then 0x6001 else 0x2001) := by
    rw [BitVec.shiftLeft_eq_concat_of_lt (by decide : 8 < 16)]
    bv_decide
  by_cases faulting : (flags.getLsbD 0 && !disabled.getLsbD 0 ||
      flags.getLsbD 1 && !disabled.getLsbD 1) = true
  · simp only [fault, faulting, if_true, code]
  · by_cases trapping : (flags.getLsbD 5 && !disabled.getLsbD 5) = true
    · simp only [fault, faulting, if_false, Bool.false_eq_true, trap, trapping, if_true, isr trapping]
    · simp only [fault, faulting, if_false, Bool.false_eq_true, trap, trapping]

theorem scalarConversionFlags (source : Source) (fpsr : Word) (sf immediate : BitVec 2)
    (unsigned : Bool) :
    let flags := (cFxFlaggedValue source fpsr sf immediate unsigned).2
    flags &&& 0x23#6 = flags := by
  unfold cFxFlaggedValue
  split
  · rfl
  · cases result : cFxNumericValue source fpsr sf immediate unsigned with
    | none =>
      change 1#6 &&& 0x23#6 = 1#6
      decide
    | some payload =>
      obtain ⟨value, inexact, away⟩ := payload
      let flags : BitVec 6 :=
        (if cFxDenormal (fill (cReadSpill source)) then 2 else 0) |||
          (if inexact then 32 else 0)
      change flags &&& 0x23#6 = flags
      dsimp only [flags]
      cases inexact <;> cases cFxDenormal (fill (cReadSpill source)) <;> decide

theorem fxFinalizeConversion (source : Source) (canonical : canonicalSource source)
    (fpsr : Word) (sf immediate : BitVec 2) (unsigned : Bool)
    (reserved : fpsr.getLsbD 12 = false) :
    let cFlags := (cFxFlaggedValue source fpsr sf immediate unsigned).2
    let cAway := ((cFxNumericValue source fpsr sf immediate unsigned).map (fun v => v.2.2)).getD false
    let flags := (fxFlaggedValue (sourceValue source) fpsr sf (immediate.getLsbD 1) unsigned).2
    let away := ((fxNumericValue (sourceValue source) fpsr sf (immediate.getLsbD 1) unsigned).map
      (fun v => v.2.2)).getD false
    cFxFinalize fpsr sf cFlags cAway = sdmFxFinalize fpsr sf flags away := by
  dsimp only
  rw [fxFinalizeMatches _ _ _ _ reserved (scalarConversionFlags _ _ _ _ _),
    fxFlaggedValueExact _ canonical, fxNumericHelperExact _ canonical]

end IA64.Floating.FixedRound

namespace IA64.Floating.FixedRound

-- Architectural FRs and PSR.MFL/MFH at the helper boundary. The FP trap
-- request subsequently clears suppression bits and enters the handler.
def visible (state : FpWriteState) : (BitVec 7 → Register) × Word :=
  (state.fr, state.psr &&& (fpModifiedBit 2 ||| fpModifiedBit 32))

inductive FxTransaction where
  | returned (state : Committed) (qualified : Bool)
  | frontFault (request : XmaFaultRequest) (before : Committed)
  | fpFault (before : (BitVec 7 → Register) × Word) (fpsr : Word) (isr : BitVec 16)
  | fpTrap (after : (BitVec 7 → Register) × Word) (fpsr : Word) (isr : BitVec 16)

def cFxTransaction (source : Source) (before : FpWriteState) (fpsr : Word)
    (op : FxOperands) (unsigned : Bool) : FxTransaction :=
  let (value, flags) := cFxFlaggedValue source fpsr op.sf op.immediate unsigned
  let away := ((cFxNumericValue source fpsr op.sf op.immediate unsigned).map
    (fun result => result.2.2)).getD false
  let staged := cProjectedWrite before op.dest value false 0 false
  match cFxFinalize fpsr op.sf flags away with
  | .returned status => .returned (staged, status) true
  | .beforeWrite isr => .fpFault (visible before) fpsr isr
  | .afterWrite status isr => .fpTrap (visible staged) status isr

def sdmFxTransaction (before : FpWriteState) (fpsr : Word) (op : FxOperands)
    (unsigned : Bool) : FxTransaction :=
  let input := before.fr op.src
  let truncate := op.immediate.getLsbD 1
  let (value, flags) := fxFlaggedValue input fpsr op.sf truncate unsigned
  let away := ((fxNumericValue input fpsr op.sf truncate unsigned).map
    (fun result => result.2.2)).getD false
  let after : FpWriteState :=
    ⟨fun index => if index = op.dest then value else before.fr index,
     markFpModified op.dest before.psr, before.live || decide (32 ≤ op.dest)⟩
  match sdmFxFinalize fpsr op.sf flags away with
  | .returned status => .returned (after, status) true
  | .beforeWrite isr => .fpFault (visible before) fpsr isr
  | .afterWrite status isr => .fpTrap (visible after) status isr

theorem fxTransactionExact (source : Source) (before : FpWriteState) (fpsr : Word)
    (op : FxOperands) (unsigned : Bool) (canonical : canonicalSource source)
    (view : sourceValue source = before.fr op.src) (writable : 1 < op.dest)
    (reserved : fpsr.getLsbD 12 = false) :
    cFxTransaction source before fpsr op unsigned = sdmFxTransaction before fpsr op unsigned := by
  have finalization := fxFinalizeConversion source canonical fpsr op.sf op.immediate unsigned reserved
  dsimp only at finalization
  rw [view] at finalization
  unfold cFxTransaction sdmFxTransaction
  dsimp only
  rw [finalization, fxFlaggedValueExact _ canonical, view]
  have valid : ¬ op.dest ≤ 1 := by bv_decide
  simp only [cProjectedWrite, if_neg valid, Bool.false_eq_true, if_false, helperMark_matches]

def cFxBundleTransaction (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (context : XmaContext) (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word) :
    FxTransaction :=
  let raw := FullDecodeSpec.slotBits low high index
  let op := cFxOperands (f10Wire unsigned low high ip index)
  match cPrepareF2 context state.psr (fxAdmissionRecord op raw ip index) with
  | .nullified => .returned (state, fpsr) false
  | .fault request => .frontFault request (state, fpsr)
  | .dispatch => cFxTransaction (read op.src) state fpsr op unsigned

def sdmFxBundleTransaction (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (predicates : Predicates) (state : FpWriteState) (fpsr : Word) : FxTransaction :=
  let raw := FullDecodeSpec.slotBits low high index
  let op := fxOperands raw
  match prepareF2 predicates state.psr (fxAdmissionRecord op raw ip index) with
  | .nullified => .returned (state, fpsr) false
  | .fault request => .frontFault request (state, fpsr)
  | .dispatch => sdmFxTransaction state fpsr op unsigned

theorem f10BundleTransactionExact (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (context : XmaContext) (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word)
    (encoded : f10Encoding unsigned low high index) (entry : XmaEntryFacts context state)
    (reserved : fpsr.getLsbD 12 = false) :
    let raw := FullDecodeSpec.slotBits low high index
    let op := fxOperands raw
    (prepareF2 context.predicates state.psr (fxAdmissionRecord op raw ip index) = .dispatch →
      canonicalSource (read op.src) ∧ sourceValue (read op.src) = state.fr op.src) →
    cFxBundleTransaction unsigned low high ip index context read state fpsr =
      sdmFxBundleTransaction unsigned low high ip index context.predicates state fpsr := by
  intro raw op views
  unfold cFxBundleTransaction sdmFxBundleTransaction
  dsimp only
  rw [f10DecodeOperands unsigned low high ip index encoded, f2Admission context state _ entry]
  change (match prepareF2 context.predicates state.psr (fxAdmissionRecord op raw ip index) with
    | .nullified => _
    | .fault request => _
    | .dispatch => _) = _
  cases admitted : prepareF2 context.predicates state.psr (fxAdmissionRecord op raw ip index)
  · rfl
  · rfl
  · obtain ⟨canonical, view⟩ := views admitted
    exact fxTransactionExact _ _ _ _ _ canonical view (f2Writable _ _ _ admitted) reserved

end IA64.Floating.FixedRound
