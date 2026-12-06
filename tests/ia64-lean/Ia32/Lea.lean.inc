/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

private def leaForm (raw modrm : BitVec 8) (code32 override locked : Bool) : BitVec 16 :=
  let width : BitVec 2 := if code32 != override then 2 else 1
  if raw = 0x8d ∧ modrm.extractLsb' 6 2 ≠ 3 then
    0#9 ++ (if locked then 1#1 else 0#1) ++ 1#1 ++ width ++ modrm.extractLsb' 3 3
  else 0

theorem leaForm_matches (raw modrm : BitVec 8) (code32 override locked : Bool) :
    cLeaForm raw modrm (if code32 then 1 else 0) (if override then 1 else 0)
      (if locked then 1 else 0) = leaForm raw modrm code32 override locked := by
  dsimp only [cLeaForm, leaForm]
  bv_decide

private def registerContribution (gprs : BitVec 3 → BitVec 64) (part : BitVec 4) : BitVec 64 :=
  if part = 15 then 0 else gprs (part.setWidth 3)

private def offsetScale (parts : BitVec 64) : BitVec 8 := (parts.extractLsb' 44 2).zeroExtend 8

private theorem scaleSupported (parts : BitVec 64) : offsetScale parts < 4 := by
  dsimp only [offsetScale]
  bv_decide

private def cEffectiveOffset (gprs : BitVec 3 → BitVec 64) (parts : BitVec 64) : BitVec 64 :=
  cAddressSum (registerContribution gprs (parts.extractLsb' 36 4))
    (registerContribution gprs (parts.extractLsb' 40 4)) (offsetScale parts)
    ((parts.extractLsb' 0 32).signExtend 64)

private def effectiveOffsetSpec (gprs : BitVec 3 → BitVec 64) (parts : BitVec 64) : BitVec 64 :=
  let base := registerContribution gprs (parts.extractLsb' 36 4)
  let index := registerContribution gprs (parts.extractLsb' 40 4)
  let displacement := (parts.extractLsb' 0 32).signExtend 64
  base + (index <<< offsetScale parts) + displacement

private theorem effectiveOffset_matches (gprs : BitVec 3 → BitVec 64) (parts : BitVec 64) :
    cEffectiveOffset gprs parts = effectiveOffsetSpec gprs parts :=
  addressSum_matches _ _ _ _ (scaleSupported parts)

private def cLeaTruncate (address32 : Bool) (offset : BitVec 64) : BitVec 64 :=
  if address32 then (cLinearAddr32 0 offset).zeroExtend 64 else (cLinearAddr16 0 offset).zeroExtend 64

private def truncateSpec (address32 : Bool) (offset : BitVec 64) : BitVec 64 :=
  if address32 then (offset.extractLsb' 0 32).zeroExtend 64 else (offset.extractLsb' 0 16).zeroExtend 64

private theorem truncate_matches (address32 : Bool) (offset : BitVec 64) :
    cLeaTruncate address32 offset = truncateSpec address32 offset := by
  cases address32 <;>
    simp [cLeaTruncate, truncateSpec, linearAddr16_matches, linearAddr32_matches]
  bv_decide

private def cLeaWrite (gprs : BitVec 3 → BitVec 64) (form : BitVec 16) (address32 : Bool)
    (parts : BitVec 64) : Option (BitVec 3 → BitVec 64) :=
  let width := form.extractLsb' 3 2
  let destination := form.extractLsb' 0 3
  let idx := (cRegisterIndex width destination).setWidth 3
  let offset := cLeaTruncate address32 (cEffectiveOffset gprs parts)
  if form.getLsbD 5 && !form.getLsbD 6 then
    some fun reg => if reg = idx then cRegisterWrite width destination (gprs idx) offset else gprs reg
  else none

private def leaWriteSpec (gprs : BitVec 3 → BitVec 64) (form : BitVec 16) (address32 : Bool)
    (parts : BitVec 64) : Option (BitVec 3 → BitVec 64) :=
  let width := form.extractLsb' 3 2
  let destination := form.extractLsb' 0 3
  let idx := registerIndex width destination
  let offset := truncateSpec address32 (effectiveOffsetSpec gprs parts)
  if form.getLsbD 5 && !form.getLsbD 6 then
    some fun reg => if reg = idx then writeRegister width destination (gprs idx) offset else gprs reg
  else none

private theorem leaWrite_matches (gprs : BitVec 3 → BitVec 64) (form : BitVec 16) (address32 : Bool)
    (parts : BitVec 64) : cLeaWrite gprs form address32 parts = leaWriteSpec gprs form address32 parts := by
  simp only [cLeaWrite, leaWriteSpec, registerIndex_matches, registerWrite_matches,
    truncate_matches, effectiveOffset_matches]

private theorem prefixHasAddressWidth (b bits seg : BitVec 8) (admitted : flagLegacyPrefix b) :
    (prefixStep b bits seg).getLsbD 4 = (bits.getLsbD 4 || b == 0x67) := by
  dsimp only [flagLegacyPrefix, prefixStep] at *
  bv_decide

private theorem scanAddressOverride (prefixes : List (BitVec 8)) (state : BitVec 32)
    (legal : ∀ b ∈ prefixes, flagLegacyPrefix b) :
    (processPrefixes prefixStep prefixes state).getLsbD 4 =
      (state.getLsbD 4 || prefixes.contains 0x67) := by
  induction prefixes generalizing state with
  | nil => simp [processPrefixes]
  | cons first rest ih =>
    change (processPrefixes prefixStep rest
      (prefixStep first (state.extractLsb' 0 8) (state.extractLsb' 8 8))).getLsbD 4 = _
    rw [ih _ (fun byte member => legal byte (by simp [member])),
      prefixHasAddressWidth _ _ _ (legal first (by simp))]
    have symmetric : (first == 0x67#8) = decide (0x67#8 = first) := by bv_decide
    simp [Bool.or_assoc, symmetric]

def cLeaSequence (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
    (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64) : Option (BitVec 3 → BitVec 64) :=
  let scan := processPrefixes cPrefixStep prefixes 0
  let address32 := code32 != scan.getLsbD 4
  let form := cLeaForm raw modrm (if code32 then 1 else 0)
    (if scan.getLsbD 3 then 1 else 0) (if scan.getLsbD 2 then 1 else 0)
  let parts := cAddressParts modrm sib encoded (if address32 then 1 else 0)
  cLeaWrite gprs form address32 parts

def leaSequenceSpec (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
    (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64) : Option (BitVec 3 → BitVec 64) :=
  let address32 := code32 != prefixes.contains 0x67
  let form := leaForm raw modrm code32 (prefixes.contains 0x66) false
  leaWriteSpec gprs form address32 (addressParts modrm sib encoded address32)

theorem leaSequenceValue_matches (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
    (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64)
    (legal : flagLegacyPrefixes prefixes) :
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs := by
  have lock : (processPrefixes cPrefixStep prefixes 0).getLsbD 2 = false :=
    (prefixSequenceKeepsLock prefixes (0#32) legal.1).trans rfl
  have width : (processPrefixes prefixStep prefixes 0).getLsbD 3 = prefixes.contains 0x66 :=
    (scanOperandOverride prefixes (0#32) legal.1).trans rfl
  have address : (processPrefixes prefixStep prefixes 0).getLsbD 4 = prefixes.contains 0x67 :=
    (scanAddressOverride prefixes (0#32) legal.1).trans rfl
  rw [processPrefixes_matches] at lock
  unfold cLeaSequence leaSequenceSpec
  simp only [processPrefixes_matches, lock, if_false, width, address, leaForm_matches,
    addressParts_matches, leaWrite_matches]

theorem leaSequence_matches (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
    (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64)
    (legal : flagLegacyPrefixes prefixes) (_sizeFits : prefixes.length + 7 ≤ 15) :
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs :=
  leaSequenceValue_matches _ _ _ _ _ _ _ legal

def leaOperandBytes (bits : BitVec 64) : BitVec 8 :=
  1 + (bits.extractLsb' 46 3).zeroExtend 8

def leaOperandBytesSpec (address32 : Bool) (modrm sib : BitVec 8) : BitVec 8 :=
  let mode := modrm.extractLsb' 6 2
  let rm := modrm.extractLsb' 0 3
  let usesSib := address32 && rm == 4
  let base := if usesSib then sib.extractLsb' 0 3 else rm
  let displacement : BitVec 8 :=
    if mode == 1 then 1
    else if address32 && (mode == 2 || (mode == 0 && base == 5)) then 4
    else if !address32 && (mode == 2 || (mode == 0 && rm == 6)) then 2
    else 0
  if mode == 3 then 1 else 1 + (if usesSib then 1 else 0) + displacement

private theorem leaOperandBytes_matches (address32 : Bool) (modrm sib : BitVec 8)
    (displacement : BitVec 32) :
    leaOperandBytes (addressParts modrm sib displacement address32) =
      leaOperandBytesSpec address32 modrm sib := by
  dsimp only [leaOperandBytes, addressParts, leaOperandBytesSpec]
  bv_decide

def cLeaContinuation (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement : BitVec 32) : BitVec 32 :=
  let address32 := code32 != (processPrefixes cPrefixStep prefixes 0).getLsbD 4
  let address := cAddressParts modrm sib displacement (if address32 then 1 else 0)
  cSequentialEip location prefixes (leaOperandBytes address)

theorem leaContinuation_matches (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement position : BitVec 32)
    (legal : flagLegacyPrefixes prefixes) (saved : location.savedPc ≠ -1)
    (address : position = location.linearPc.setWidth 32 - location.csBase.setWidth 32)
    (relative : location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) :
    cLeaContinuation location code32 prefixes modrm sib displacement =
      sequentialEipSpec position prefixes (leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib) := by
  have overrideAddress : (processPrefixes prefixStep prefixes 0).getLsbD 4 = prefixes.contains 0x67 :=
    (scanAddressOverride prefixes (0#32) legal.1).trans rfl
  simp only [cLeaContinuation, processPrefixes_matches, overrideAddress, addressParts_matches, leaOperandBytes_matches]
  exact sequentialEip_matches _ _ _ _ saved address relative

theorem leaRegisterResultWithContinuation :
(∀ (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
  (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs) ∧
(∀ (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement position : BitVec 32),
    flagLegacyPrefixes prefixes → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    cLeaContinuation location code32 prefixes modrm sib displacement =
      sequentialEipSpec position prefixes (leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib)) :=
  ⟨leaSequence_matches, leaContinuation_matches⟩

end IA64.IA32Logic
