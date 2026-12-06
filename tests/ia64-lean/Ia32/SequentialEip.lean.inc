/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

def immediateSize (width : BitVec 2) : BitVec 8 := 1#8 <<< width.zeroExtend 8

private theorem immediateSize_matches (width : BitVec 2) (supported : width < 3) :
    cMovImmediateSize width = immediateSize width := by
  dsimp only [cMovImmediateSize, immediateSize]
  bv_decide

def cSequentialEip (location : FlagContext) (prefixes : List (BitVec 8))
    (extraBytes : BitVec 8) : BitVec 32 :=
  let pc := cFlagAdvance prefixes location.linearPc + extraBytes.zeroExtend 64
  if location.savedPc = -1 then location.storedEip.setWidth 32
  else if location.pcRelative then (cRelativeEip pc location.savedPc location.storedEip).setWidth 32
  else cAbsoluteEip pc location.csBase

def sequentialEipSpec (position : BitVec 32) (prefixes : List (BitVec 8))
    (extraBytes : BitVec 8) : BitVec 32 :=
  position + (BitVec.ofNat 64 (prefixes.length + 1)).setWidth 32 + extraBytes.zeroExtend 32

theorem sequentialEip_matches (location : FlagContext) (prefixes : List (BitVec 8))
    (extraBytes : BitVec 8) (position : BitVec 32)
    (saved : location.savedPc ≠ -1)
    (address : position = location.linearPc.setWidth 32 - location.csBase.setWidth 32)
    (relative : location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) :
    cSequentialEip location prefixes extraBytes = sequentialEipSpec position prefixes extraBytes := by
  simp only [cSequentialEip, flagAdvance_matches, sequentialEipSpec, address, if_neg saved]
  generalize relativeMode : location.pcRelative = pcRelative at relative ⊢
  cases pcRelative
  · simp only [Bool.false_eq_true, if_false, absoluteEip_matches]
    generalize location.linearPc = start
    generalize location.csBase = base
    generalize BitVec.ofNat 64 (prefixes.length + 1) = byteOffset
    bv_decide
  · have snapshot := relative rfl
    simp only [if_true, relativeEip_matches, snapshot]
    generalize location.linearPc = start
    generalize location.csBase = base
    generalize location.savedPc = save
    generalize BitVec.ofNat 64 (prefixes.length + 1) = byteOffset
    bv_decide

def cMovContinuation (location : FlagContext) (prefixes : List (BitVec 8))
    (width : BitVec 2) : BitVec 32 :=
  cSequentialEip location prefixes (cMovImmediateSize width)

theorem movContinuation_matches (location : FlagContext) (prefixes : List (BitVec 8))
    (width : BitVec 2) (position : BitVec 32) (supported : width < 3)
    (saved : location.savedPc ≠ -1)
    (address : position = location.linearPc.setWidth 32 - location.csBase.setWidth 32)
    (relative : location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) :
    cMovContinuation location prefixes width =
      sequentialEipSpec position prefixes (immediateSize width) := by
  rw [cMovContinuation, immediateSize_matches width supported]
  exact sequentialEip_matches _ _ _ _ saved address relative

end IA64.IA32Logic
