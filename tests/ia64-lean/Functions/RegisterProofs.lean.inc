/- SPDX-License-Identifier: GPL-2.0-or-later -/

theorem pgrTag_matches (lo hi : Word) (p : BitVec 32) (defined : p < 128) :
    cPgrTag lo hi p = pgrTag (hi ++ lo) p := by
  unfold cPgrTag pgrTag
  bv_decide

theorem markStackDirty_matches (lo hi : Word) (reg : BitVec 32) :
    cMarkStackDirty lo hi reg = markStackDirty (hi ++ lo) reg := by
  unfold cMarkStackDirty markStackDirty
  bv_decide

theorem sfShift_matches (sf : BitVec 32) : cSfShift sf = statusFieldOffset sf := by
  have h' : (sf &&& 3) = (sf.extractLsb' 0 2).zeroExtend 32 := by bv_decide
  unfold cSfShift statusFieldOffset
  rw [h']
  generalize sf.extractLsb' 0 2 = field
  decide +revert

theorem sfControls_matches (fpsr : Word) (sf : BitVec 32) :
    cSfControls fpsr sf = statusControls fpsr sf := by
  unfold cSfControls statusControls
  rw [sfShift_matches]
  generalize statusFieldOffset sf = n
  bv_decide

theorem sfFlags_matches (fpsr : Word) (sf : BitVec 32) :
    cSfFlags fpsr sf = statusFlags fpsr sf := by
  unfold cSfFlags statusFlags
  rw [sfShift_matches]
  have h : statusFieldOffset sf ≤ 45 := by
    unfold statusFieldOffset
    split <;> decide
  generalize statusFieldOffset sf = n at *
  bv_decide

theorem signedMagnitude_matches (v : BitVec 32) :
    cSignedMagnitude v = signedMagnitude v := by
  unfold cSignedMagnitude signedMagnitude
  bv_decide

theorem rscReserved_matches (v : Word) : cRscReserved v = rscReserved v := by
  unfold cRscReserved rscReserved
  bv_decide

theorem pfsReserved_matches (v : Word) : cPfsReserved v = pfsReserved v := by
  unfold cPfsReserved pfsReserved
  bv_decide

theorem breakpointLevel_matches (c : Word) (p : Byte) :
    cBreakpointLevel c p = breakpointLevel c p := by
  unfold cBreakpointLevel breakpointLevel
  bv_decide

theorem breakpointAddress_matches (r a m : Word) :
    cBreakpointAddress r a m = breakpointAddress r a m := by
  unfold cBreakpointAddress breakpointAddress
  bv_decide
