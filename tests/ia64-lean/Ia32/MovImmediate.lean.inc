/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

private def movFormSpec (raw : BitVec 8) (code32 override locked : Bool) : BitVec 16 :=
  let width : BitVec 2 :=
    if raw.getLsbD 3 then if code32 != override then 2 else 1 else 0
  if raw.extractLsb' 4 4 = 0xb then
    0#8 ++ (if locked then 1#1 else 0#1) ++ 1#1 ++ 0#1 ++ width ++ raw.extractLsb' 0 3
  else 0

theorem movImmediateForm_matches (raw : BitVec 8) (code32 override locked : Bool) :
    cMovImmediateForm raw (if code32 then 1 else 0) (if override then 1 else 0)
      (if locked then 1 else 0) = movFormSpec raw code32 override locked := by
  dsimp only [cMovImmediateForm, movFormSpec]
  bv_decide

private theorem prefixHasWidth (b bits seg : BitVec 8) (admitted : flagLegacyPrefix b) :
    (prefixStep b bits seg).getLsbD 3 = (bits.getLsbD 3 || b == 0x66) := by
  dsimp only [flagLegacyPrefix, prefixStep] at *
  bv_decide

private theorem scanOperandOverride (prefixes : List (BitVec 8)) (state : BitVec 32)
    (legal : ∀ b ∈ prefixes, flagLegacyPrefix b) :
    (processPrefixes prefixStep prefixes state).getLsbD 3 =
      (state.getLsbD 3 || prefixes.contains 0x66) := by
  induction prefixes generalizing state with
  | nil => simp [processPrefixes]
  | cons first rest ih =>
    change (processPrefixes prefixStep rest
      (prefixStep first (state.extractLsb' 0 8) (state.extractLsb' 8 8))).getLsbD 3 = _
    rw [ih _ (fun byte member => legal byte (by simp [member])),
      prefixHasWidth _ _ _ (legal first (by simp))]
    have symmetric : (first == 0x66#8) = decide (0x66#8 = first) := by bv_decide
    simp [Bool.or_assoc, symmetric]

private def cMovWidth (f : BitVec 16) : BitVec 2 := f.extractLsb' 3 2

/-- Pre-optimization generic TCG register-immediate data operations. -/
inductive MovImmediateOp where
  | movT0 (value : BitVec 64)
  | deposit (dst : BitVec 3) (offset length : Nat)
  | extract (dst : BitVec 3) (offset length : Nat)
  | andImmediate (dst : BitVec 3) (mask : BitVec 64)
  deriving DecidableEq

private def cMovWrite (extract32 : Bool) (width : BitVec 2) (slot : BitVec 3) :
    MovImmediateOp :=
  let reg := (cRegisterIndex width slot).setWidth 3
  if width = 0 then .deposit reg (if slot.getLsbD 2 then 8 else 0) 8
  else if width = 1 then .deposit reg 0 16
  else if extract32 then .extract reg 0 32 else .andImmediate reg 0xffffffff

private def expectedWrite (extract32 : Bool) (width : BitVec 2) (slot : BitVec 3) :
    MovImmediateOp :=
  let reg := registerIndex width slot
  if highByte width slot then .deposit reg 8 8
  else if width = 0 then .deposit reg 0 8
  else if width = 1 then .deposit reg 0 16
  else if extract32 then .extract reg 0 32 else .andImmediate reg 0xffffffff

private theorem write_matches (extract32 : Bool) (width : BitVec 2) (slot : BitVec 3) :
    cMovWrite extract32 width slot = expectedWrite extract32 width slot := by
  rw [cMovWrite, registerIndex_matches]
  by_cases byte : width = 0
  · subst width
    cases high : slot.getLsbD 2 <;>
      simp only [expectedWrite, highByte, high, beq_self_eq_true, Bool.true_and,
        Bool.false_eq_true, if_false, if_true]
  · simp only [expectedWrite, highByte, byte, beq_iff_eq, Bool.and_eq_true,
      false_and, if_false]

private def cMovImmediate (extract32 : Bool) (form : BitVec 16) (bytes : BitVec 32) :
    Option (List MovImmediateOp) :=
  if form.getLsbD 6 && !form.getLsbD 7 then
    some [.movT0 (cImmediate (cMovWidth form) bytes),
      cMovWrite extract32 (cMovWidth form) (form.extractLsb' 0 3)]
  else none

def cMovSequence (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw : BitVec 8)
    (bytes : BitVec 32) : Option (List MovImmediateOp) :=
  let scan := processPrefixes cPrefixStep prefixes 0
  let form := cMovImmediateForm raw (if code32 then 1 else 0)
    (if scan.getLsbD 3 then 1 else 0) (if scan.getLsbD 2 then 1 else 0)
  cMovImmediate extract32 form bytes

def movSequenceSpec (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw : BitVec 8)
    (bytes : BitVec 32) : Option (List MovImmediateOp) :=
  let width : BitVec 2 :=
    if raw.getLsbD 3 then if code32 != prefixes.contains 0x66 then 2 else 1 else 0
  if raw.extractLsb' 4 4 = 0xb then
    some [.movT0 (immediateValue width bytes), expectedWrite extract32 width (raw.extractLsb' 0 3)]
  else none

private theorem formWidth (raw : BitVec 8) (code32 override : Bool)
    (isMov : raw.extractLsb' 4 4 = 0xb) :
    let form := movFormSpec raw code32 override false
    let width : BitVec 2 := if raw.getLsbD 3 then if code32 != override then 2 else 1 else 0
    form.getLsbD 6 = true ∧ form.getLsbD 7 = false ∧ cMovWidth form = width ∧
      form.extractLsb' 0 3 = raw.extractLsb' 0 3 ∧ width < 3 := by
  dsimp only [movFormSpec, cMovWidth]
  bv_decide

theorem movImmediatePublication (extract32 code32 : Bool) (prefixes : List (BitVec 8))
    (raw : BitVec 8) (bytes : BitVec 32) (legal : ∀ b ∈ prefixes, flagLegacyPrefix b) :
    cMovSequence extract32 code32 prefixes raw bytes =
      movSequenceSpec extract32 code32 prefixes raw bytes := by
  have lock : (processPrefixes cPrefixStep prefixes 0).getLsbD 2 = false :=
    (prefixSequenceKeepsLock prefixes (0#32) legal).trans rfl
  have width : (processPrefixes prefixStep prefixes 0).getLsbD 3 = prefixes.contains 0x66 :=
    (scanOperandOverride prefixes (0#32) legal).trans rfl
  unfold cMovSequence
  simp only [lock, if_false]
  rw [processPrefixes_matches, width, movImmediateForm_matches]
  by_cases isMov : raw.extractLsb' 4 4 = 0xb#4
  · obtain ⟨valid, unlocked, actualWidth, reg, legalWidth⟩ :=
      formWidth raw code32 (prefixes.contains 0x66) isMov
    simp only [cMovImmediate, movSequenceSpec, isMov, valid, unlocked, actualWidth, reg, true_and,
      immediate_matches _ bytes legalWidth, write_matches, Bool.not_false, Bool.and_self, if_true, BitVec.reduceEq]
  · simp [cMovImmediate, movSequenceSpec, movFormSpec, isMov]

theorem movImmediateLane (width : BitVec 2) (reg : BitVec 3) (old : BitVec 64)
    (imm : BitVec 32) (valid : width < 3) :
    cRegisterWrite width reg old (cImmediate width imm) =
      writeRegister width reg old (imm.zeroExtend 64) := by
  rw [registerWrite_matches, immediate_matches _ _ valid]
  dsimp only [writeRegister, immediateValue, highByte]
  bv_decide

theorem movImmediateAccepted :
  (∀ (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw : BitVec 8) (bytes : BitVec 32),
    flagLegacyPrefixes prefixes → prefixes.length + 5 ≤ 15 →
    cMovSequence extract32 code32 prefixes raw bytes = movSequenceSpec extract32 code32 prefixes raw bytes) ∧
  (∀ (width : BitVec 2) (reg : BitVec 3) (old : BitVec 64) (imm : BitVec 32),
    width < 3 → cRegisterWrite width reg old (cImmediate width imm) =
      writeRegister width reg old (imm.zeroExtend 64)) := by
  exact ⟨fun extract32 code32 prefixes raw bytes legal _ =>
    movImmediatePublication extract32 code32 prefixes raw bytes legal.1, movImmediateLane⟩

end IA64.IA32Logic
