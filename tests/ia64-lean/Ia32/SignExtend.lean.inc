/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64.IA32Logic
set_option maxRecDepth 16384
set_option maxHeartbeats 0

def signExtendFormSpec (raw : BitVec 8) (wide : Bool) : BitVec 16 :=
  let width : BitVec 16 := if wide then 128 else 64
  if raw = 0x98 then 0x100 ||| width
  else if raw = 0x99 then 0x210 ||| width
  else 0

theorem signExtendDecode_matches (raw : BitVec 8) (code32 : Bool) (prefixes : List (BitVec 8))
    (legal : flagLegacyPrefixes prefixes) :
    cSignExtendForm raw (if code32 != (processPrefixes cPrefixStep prefixes 0).getLsbD 3 then 1 else 0) =
      signExtendFormSpec raw (code32 != prefixes.contains 0x66) := by
  rw [processPrefixes_matches, scanOperandOverride prefixes (0#32) legal.1]
  generalize (code32 != prefixes.contains 0x66) = wide
  dsimp only [cSignExtendForm, signExtendFormSpec]
  bv_decide

private def signedField (word : BitVec 64) (offset length : Nat) : BitVec 64 :=
  (word.extractLsb' offset length).signExtend 64

structure SignExtractCapabilities where
  direct : Bool
  fromZero : Bool
  narrow : Bool

private def cSignExtract (cap : SignExtractCapabilities) (word : BitVec 64)
    (offset length : Nat) : BitVec 64 :=
  if cap.direct then signedField word offset length
  else if cap.fromZero then (signedField word 0 (offset + length)).sshiftRight offset
  else if cap.narrow then signedField (word >>> offset) 0 length
  else ((word <<< (64 - length - offset)) : BitVec 64).sshiftRight (64 - length)

def cSignExtendWriteback (cap : SignExtractCapabilities) (raw : BitVec 8) (wide : Bool)
    (gprs : BitVec 3 → BitVec 64) : BitVec 3 → BitVec 64 :=
  let form := cSignExtendForm raw (if wide then 1 else 0)
  let src := form.extractLsb' 0 3
  let dst := form.extractLsb' 3 3
  let width := form.extractLsb' 6 2
  let split : BitVec 1 := if form.getLsbD 9 then 1 else 0
  let offset := (cSignExtendOffset split (width.extractLsb' 1 1)).toNat
  let len := (cSignExtendLength split (width.extractLsb' 1 1)).toNat
  fun r => if form ≠ 0 ∧ r = dst then
    cRegisterWrite width dst (gprs dst) (cSignExtract cap (cRegisterRead width src (gprs src)) offset len)
  else gprs r

private def signExtendValueSpec (split wide : Bool)
    (source previous : BitVec 64) : BitVec 64 :=
  if split then
    if wide then (if source.getLsbD 31 then 0xffffffff else 0)
    else previous.extractLsb' 16 48 ++ (if source.getLsbD 15 then 0xffff#16 else 0#16)
  else if wide then ((source.extractLsb' 0 16).signExtend 32).zeroExtend 64
  else previous.extractLsb' 16 48 ++ (source.extractLsb' 0 8).signExtend 16

def signExtendWritebackSpec (raw : BitVec 8) (wide : Bool)
    (gprs : BitVec 3 → BitVec 64) : BitVec 3 → BitVec 64 :=
  fun r =>
    if raw = 0x98 ∧ r = 0 then signExtendValueSpec false wide (gprs 0) (gprs 0)
    else if raw = 0x99 ∧ r = 2 then signExtendValueSpec true wide (gprs 0) (gprs 2)
    else gprs r

private theorem signExtendForm_matches (raw : BitVec 8) (wide : Bool) :
    cSignExtendForm raw (if wide then 1 else 0) = signExtendFormSpec raw wide := by
  dsimp only [cSignExtendForm, signExtendFormSpec]
  bv_decide

private theorem signExtendRead_matches (wide : Bool) (word : BitVec 64) :
    cRegisterRead (if wide then 2 else 1) 0 word = word := by
  cases wide <;> dsimp only [cRegisterRead] <;> bv_decide

private theorem signExtendLane_matches (cap : SignExtractCapabilities) (split wide : Bool)
    (source previous : BitVec 64) :
    let width : BitVec 8 := if wide then 2 else 1
    let dst : BitVec 3 := if split then 2 else 0
    let kind : BitVec 1 := if split then 1 else 0
    cRegisterWrite (width.setWidth 2) dst previous
      (cSignExtract cap (cRegisterRead (width.setWidth 2) 0 source)
        (cSignExtendOffset kind (width.extractLsb' 1 1)).toNat (cSignExtendLength kind (width.extractLsb' 1 1)).toNat) =
      signExtendValueSpec split wide source previous := by
  have read : cRegisterRead ((if wide then 2#8 else 1#8).setWidth 2) 0 source = source := by
    cases wide <;> exact signExtendRead_matches _ _
  dsimp only
  rw [read, registerWrite_matches]
  cases cap with
  | mk direct fromZero narrow =>
    cases direct <;> cases fromZero <;> cases narrow <;>
      cases split <;> cases wide <;>
      simp (config := { decide := true }) [cSignExtract, signedField, cSignExtendOffset,
        cSignExtendLength, writeRegister, highByte, signExtendValueSpec] <;> bv_decide

theorem signExtendWriteback_matches (cap : SignExtractCapabilities) (raw : BitVec 8)
    (wide : Bool) (gprs : BitVec 3 → BitVec 64) :
    cSignExtendWriteback cap raw wide gprs = signExtendWritebackSpec raw wide gprs := by
  funext r
  unfold cSignExtendWriteback signExtendWritebackSpec
  rw [signExtendForm_matches]
  unfold signExtendFormSpec
  by_cases cbw : raw = 0x98#8
  · subst raw
    cases wide <;> simp <;> split <;>
      first | rfl | exact signExtendLane_matches cap false _ _ _
  by_cases cwd : raw = 0x99#8
  · subst raw
    cases wide <;> simp <;> split <;>
      first | rfl | exact signExtendLane_matches cap true _ _ _
  simp [cbw, cwd]

theorem signExtendPublication :
    (∀ (raw : BitVec 8) (code32 : Bool) (prefixes : List (BitVec 8)),
      flagLegacyPrefixes prefixes →
      cSignExtendForm raw (if code32 != (processPrefixes cPrefixStep prefixes 0).getLsbD 3 then 1 else 0) =
        signExtendFormSpec raw (code32 != prefixes.contains 0x66)) ∧
    (∀ (cap : SignExtractCapabilities) (raw : BitVec 8) (wide : Bool) (gprs : BitVec 3 → BitVec 64),
      cSignExtendWriteback cap raw wide gprs = signExtendWritebackSpec raw wide gprs) :=
  ⟨signExtendDecode_matches, signExtendWriteback_matches⟩

end IA64.IA32Logic
