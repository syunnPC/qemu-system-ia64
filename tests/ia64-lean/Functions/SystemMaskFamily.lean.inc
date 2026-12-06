/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace SystemMaskFamily

open FullDecodeSpec
open NativeTransferEmission (Options)
open StatusRegisterWriteEmission (Kind)

structure Commit where
  psr : Word
  icInflight : Bool
  interruptDeferred : Bool
  flushProtectionKeys : Bool
  swapBank : Bool

def install (old next : Word) (inflight deferred : Bool) : Commit :=
  let changed := old ^^^ next
  let inflight' := inflight || changed.getLsbD 13
  let deferred' :=
    if !next.getLsbD 14 || next.getLsbD 34 then false
    else if changed.getLsbD 14 && inflight' then true
    else deferred
  ⟨next, inflight', deferred', changed.getLsbD 15, changed.getLsbD 44⟩

def cUpdate (kind : Kind) (old mask : Word) (inflight deferred : Bool) : Commit :=
  install old (if kind = .setMask then old ||| mask else old &&& ~~~mask) inflight deferred

inductive Outcome where
  | nullified (psr : Word)
  | privileged (psr : Word)
  | reserved (psr : Word)
  | virtualization (psr : Word)
  | completed (state : Commit)

def cStep (kind : Kind) (f : Options) (qp : Bool) (cpl : BitVec 2) (old mask : Word)
    (inflight deferred : Bool) : Outcome :=
  if !qp then .nullified old
  else if cpl ≠ 0 then .privileged old
  else if mask &&& ~~~(StatusRegisterWriteEmission.cAllowed f kind) ≠ 0 then .reserved old
  else if f.virtualization && old.getLsbD 46 then .virtualization old
  else .completed (cUpdate kind old mask inflight deferred)

def sdmStep (kind : Kind) (virtualized qp : Bool) (cpl : BitVec 2) (old mask : Word)
    (inflight deferred : Bool) : Outcome :=
  if !qp then .nullified old
  else if cpl ≠ 0 then .privileged old
  else if mask &&& 0xfee03e#64 ≠ mask then .reserved old
  else if virtualized && old.getLsbD 46 then .virtualization old
  else
    let next := if kind = .setMask then old ||| (mask &&& 0xffffff#64)
      else old &&& ~~~(mask &&& 0xffffff#64)
    .completed (install old next inflight deferred)

theorem stepMatches (kind : Kind) (maskForm : kind ≠ .mov) (f : Options)
    (qp : Bool) (cpl : BitVec 2) (old mask : Word) (inflight deferred : Bool) :
    cStep kind f qp cpl old mask inflight deferred =
      sdmStep kind f.virtualization qp cpl old mask inflight deferred := by
  have allowed : StatusRegisterWriteEmission.cAllowed f kind = 0xfee03e#64 := by
    rw [StatusRegisterWriteEmission.allowedPublication]
    cases kind <;> simp_all [StatusRegisterWriteEmission.allowed]
  have splitMask : (mask &&& 0xffffffffff011fc1#64 = 0#64) ↔ mask &&& 0xfee03e#64 = mask := by bv_decide
  unfold cStep sdmStep
  rw [allowed]
  by_cases legal : mask &&& 0xfee03e#64 = mask
  · have low24 : mask &&& 0xffffff#64 = mask := by bv_decide
    simp [legal, low24, cUpdate, splitMask]
  · simp [legal, splitMask]

theorem keepsBank (kind : Kind) (old mask : Word) (inflight deferred : Bool)
    (allowed : mask &&& 0xfee03e#64 = mask) :
    (cUpdate kind old mask inflight deferred).swapBank = false := by
  unfold cUpdate install
  cases kind <;> simp only [if_true, if_false, reduceCtorEq] <;> bv_decide

def Family (kind : Kind) : Prop :=
  (∃ low high index, aBundleEncoding FullDecodeImplementation.reservedUnit
    FullDecodeImplementation.mUnit FullDecodeImplementation.iUnit FullDecodeImplementation.bUnit
    FullDecodeImplementation.fUnit FullDecodeImplementation.lUnit FullDecodeImplementation.xUnit
    (StatusRegisterWriteEmission.format kind) low high index) ∧
  StatusRegisterWriteEmission.Contract kind ∧
  (∀ f qp cpl old mask inflight deferred, cStep kind f qp cpl old mask inflight deferred =
    sdmStep kind f.virtualization qp cpl old mask inflight deferred) ∧
  (∀ old mask inflight deferred, mask &&& 0xfee03e#64 = mask →
    (cUpdate kind old mask inflight deferred).swapBank = false)

theorem setFamily : Family .setMask := by
  refine ⟨⟨0x600000000#64, 0, 0, ?_⟩, StatusRegisterWriteEmission.setPublication,
    stepMatches .setMask (by decide), keepsBank .setMask⟩
  unfold aBundleEncoding formUnit aEncoding StatusRegisterWriteEmission.format memorySystemEncoding
  decide

theorem resetFamily : Family .resetMask := by
  refine ⟨⟨0x700000000#64, 0, 0, ?_⟩, StatusRegisterWriteEmission.resetPublication,
    stepMatches .resetMask (by decide), keepsBank .resetMask⟩
  unfold aBundleEncoding formUnit aEncoding StatusRegisterWriteEmission.format memorySystemEncoding
  decide

end SystemMaskFamily
