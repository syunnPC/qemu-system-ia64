/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

private def movRegisterForm (raw modrm : BitVec 8) (code32 override locked : Bool) : BitVec 16 :=
  let width : BitVec 2 := if raw.getLsbD 0 then if code32 != override then 2 else 1 else 0
  let reg := modrm.extractLsb' 3 3
  let rm := modrm.extractLsb' 0 3
  let destination := if raw.getLsbD 1 then reg else rm
  let source := if raw.getLsbD 1 then rm else reg
  if raw.extractLsb' 2 6 = 34 ∧ modrm.extractLsb' 6 2 = 3 then
    0#6 ++ (if locked then 1#1 else 0#1) ++ 1#1 ++ width ++ destination ++ source
  else 0

theorem movRegisterForm_matches (raw modrm : BitVec 8) (code32 override locked : Bool) :
    cMovRegForm raw modrm (if code32 then 1 else 0) (if override then 1 else 0)
      (if locked then 1 else 0) = movRegisterForm raw modrm code32 override locked := by
  dsimp only [cMovRegForm, movRegisterForm]
  bv_decide

inductive MovRegisterOp where
  | movT0Reg (src : BitVec 3)
  | shiftT0Reg (src : BitVec 3) (amount : Nat)
  | write (op : MovImmediateOp)
  deriving DecidableEq

private def cMoveRegister (canExtract : Bool) (form : BitVec 16) : Option (List MovRegisterOp) :=
  let src := form.extractLsb' 0 3
  let dst := form.extractLsb' 3 3
  let width := form.extractLsb' 6 2
  let physical := (cRegisterIndex width src).setWidth 3
  if form.getLsbD 8 && !form.getLsbD 9 then
    some [if width == 0 && src.getLsbD 2 then .shiftT0Reg physical 8 else .movT0Reg physical,
      .write (cMovWrite canExtract width dst)]
  else none

private def expectedMoveRegister (canExtract : Bool) (form : BitVec 16) : Option (List MovRegisterOp) :=
  let src := form.extractLsb' 0 3
  let dst := form.extractLsb' 3 3
  let width := form.extractLsb' 6 2
  let physical := registerIndex width src
  if form.getLsbD 8 && !form.getLsbD 9 then
    some [if highByte width src then .shiftT0Reg physical 8 else .movT0Reg physical,
      .write (expectedWrite canExtract width dst)]
  else none

theorem movRegisterPublication (canExtract code32 override locked : Bool) (raw modrm : BitVec 8) :
    cMoveRegister canExtract (cMovRegForm raw modrm (if code32 then 1 else 0)
      (if override then 1 else 0) (if locked then 1 else 0)) =
    expectedMoveRegister canExtract (movRegisterForm raw modrm code32 override locked) := by
  simp only [cMoveRegister, expectedMoveRegister, movRegisterForm_matches, registerIndex_matches,
    write_matches, highByte]

def cMoveRegisterValue (width : BitVec 2) (dst src : BitVec 3)
    (gprs : BitVec 3 → BitVec 64) : BitVec 3 → BitVec 64 :=
  let output := (cRegisterIndex width dst).setWidth 3
  let input := (cRegisterIndex width src).setWidth 3
  let result := cRegisterWrite width dst (gprs output) (cRegisterRead width src (gprs input))
  fun r => if r = output then result else gprs r

def moveRegisterValue (width : BitVec 2) (dst src : BitVec 3)
    (gprs : BitVec 3 → BitVec 64) : BitVec 3 → BitVec 64 :=
  let output := registerIndex width dst
  let input := registerIndex width src
  let result := writeRegister width dst (gprs output) (registerValue width src (gprs input))
  fun r => if r = output then result else gprs r

private theorem readBeforeWrite (width : BitVec 2) (dst src : BitVec 3)
    (before value : BitVec 64) :
    writeRegister width dst before (cRegisterRead width src value) =
      writeRegister width dst before (registerValue width src value) := by
  dsimp only [cRegisterRead, writeRegister, registerValue, highByte]
  bv_decide

theorem moveRegisterValue_matches (width : BitVec 2) (dst src : BitVec 3) (gprs : BitVec 3 → BitVec 64) :
    cMoveRegisterValue width dst src gprs = moveRegisterValue width dst src gprs := by
  simp only [cMoveRegisterValue, moveRegisterValue, registerIndex_matches, registerWrite_matches,
    readBeforeWrite]

def cMovRegisterSequence (canExtract code32 : Bool) (prefixes : List (BitVec 8))
    (raw modrm : BitVec 8) : Option (List MovRegisterOp) :=
  let scan := processPrefixes cPrefixStep prefixes 0
  cMoveRegister canExtract (cMovRegForm raw modrm (if code32 then 1 else 0)
    (if scan.getLsbD 3 then 1 else 0) (if scan.getLsbD 2 then 1 else 0))

def expectedMovRegisterSequence (canExtract code32 : Bool) (prefixes : List (BitVec 8))
    (raw modrm : BitVec 8) : Option (List MovRegisterOp) :=
  expectedMoveRegister canExtract (movRegisterForm raw modrm code32 (prefixes.contains 0x66) false)

theorem movRegisterSequence_matches (canExtract code32 : Bool) (prefixes : List (BitVec 8))
    (raw modrm : BitVec 8) (legal : flagLegacyPrefixes prefixes) (_sizeFits : prefixes.length + 2 ≤ 15) :
    cMovRegisterSequence canExtract code32 prefixes raw modrm =
      expectedMovRegisterSequence canExtract code32 prefixes raw modrm := by
  have lock : (processPrefixes cPrefixStep prefixes 0).getLsbD 2 = false :=
    (prefixSequenceKeepsLock prefixes (0#32) legal.1).trans rfl
  have width : (processPrefixes prefixStep prefixes 0).getLsbD 3 = prefixes.contains 0x66 :=
    (scanOperandOverride prefixes (0#32) legal.1).trans rfl
  unfold cMovRegisterSequence expectedMovRegisterSequence
  simp only [lock, if_false]
  rw [processPrefixes_matches, width, movRegisterForm_matches]
  simp only [cMoveRegister, expectedMoveRegister, registerIndex_matches, write_matches, highByte]

theorem movRegisterAccepted :
  (∀ (canExtract code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm : BitVec 8),
    flagLegacyPrefixes prefixes → prefixes.length + 2 ≤ 15 →
      cMovRegisterSequence canExtract code32 prefixes raw modrm =
        expectedMovRegisterSequence canExtract code32 prefixes raw modrm) ∧
  (∀ (width : BitVec 2) (dst src : BitVec 3) (gprs : BitVec 3 → BitVec 64),
    cMoveRegisterValue width dst src gprs = moveRegisterValue width dst src gprs) :=
  ⟨movRegisterSequence_matches, moveRegisterValue_matches⟩

end IA64.IA32Logic
