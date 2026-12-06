/- SPDX-License-Identifier: GPL-2.0-or-later -/

private theorem natOfSlice {n m : Nat} (v : BitVec n) (wide : n ≤ m) :
    (v.zeroExtend m).toNat = v.toNat := by
  rw [BitVec.toNat_setWidth]
  exact Nat.mod_eq_of_lt (Nat.lt_of_lt_of_le v.isLt (Nat.pow_le_pow_right (by decide) wide))

theorem dahrRead_matches (file : RegisterFile) (index : Word) :
    cDahrRead file index = localityRead file index := by
  unfold cDahrRead localityRead
  have h : index &&& 7 = (index.extractLsb' 0 3).zeroExtend 64 := by bv_decide
  rw [h, natOfSlice _ (by decide)]
  generalize file (index.extractLsb' 0 3).toNat = bits
  bv_decide

theorem dahrWrite_matches (file : RegisterFile) (index : BitVec 32) (value : Word) (reg : Nat) :
    cDahrWrite file index value reg = localityWrite file index value reg := by
  unfold cDahrWrite localityWrite
  have h : index &&& 7 = (index.extractLsb' 0 3).zeroExtend 32 := by bv_decide
  have v : value &&& 0x7ff = (value.extractLsb' 0 11).zeroExtend 64 := by bv_decide
  rw [h, natOfSlice _ (by decide), v]
  by_cases eq : (index.extractLsb' 0 3).toNat = reg
  · simp only [eq, eq_true, if_true]
  · simp only [eq, Ne.symm eq, if_false]

theorem rrRead_matches (file : RegisterFile) (address : Word) :
    cRrRead file address = regionRead file address := by
  unfold cRrRead regionRead
  have h : ((address >>> (61 : Word)) &&& 7).truncate 32 =
      (address.extractLsb' 61 3).zeroExtend 32 := by bv_decide
  have bounded : (address.extractLsb' 61 3).zeroExtend 32 < 8 := by bv_decide
  simp only [h, bounded, if_true, natOfSlice _ (by decide : 3 ≤ 32)]

theorem msrRead_matches (file : RegisterFile) (index : Word) :
    cMsrRead file index = msrRead file index := by
  unfold cMsrRead msrRead
  rfl

theorem msrWrite_matches (file : RegisterFile) (index : Word) (value : Word) (reg : Nat) :
    cMsrWrite file index value reg = msrWrite file index value reg := by
  unfold cMsrWrite msrWrite
  change (if index.toNat < 1024 then if index.toNat = reg then value else file reg else file reg) = _
  by_cases h : index.toNat = reg
  · subst reg
    simp
  · simp [h, Ne.symm h]

private theorem debugIndex (index : BitVec 32) :
    index &&& 255 = (index.extractLsb' 0 8).zeroExtend 32 := by bv_decide

private theorem debugIndexBound (index : BitVec 8) :
    index.zeroExtend 32 < 8 ↔ index.toNat < 8 := by
  rw [BitVec.lt_def, natOfSlice _ (by decide)]
  rfl

private theorem debugIndexParity (index : BitVec 8) :
    (index.zeroExtend 32 &&& 1) = 0 ↔ index.toNat % 2 = 0 := by
  decide +revert

private theorem debugRead_matches (file : RegisterFile) (index : BitVec 32) :
    cDebugRead 8 file index = debugRead file index := by
  unfold cDebugRead debugRead
  rw [debugIndex]
  generalize index.extractLsb' 0 8 = n
  have guard : 8 ≤ n.zeroExtend 32 ↔ ¬ n.toNat < 8 := by
    rw [← debugIndexBound]
    bv_decide
  simp only [guard, natOfSlice _ (by decide : 8 ≤ 32)]
  split <;> simp_all

theorem dbrRead_matches (file : RegisterFile) (index : BitVec 32) :
    cDbrRead file index = debugRead file index := debugRead_matches file index

theorem ibrRead_matches (file : RegisterFile) (index : BitVec 32) :
    cIbrRead file index = debugRead file index := debugRead_matches file index

private theorem debugWrite_matches (instruction : Bool) (file : RegisterFile) (index : BitVec 32)
    (value : Word) (reg : Nat) :
    cDebugWrite 8 (if instruction then 0x7000000000000000 else 0x3000000000000000) file index value reg =
      debugWrite instruction file index value reg := by
  have bits : value &&& ~~~(if instruction then (0x7000000000000000 : Word) else 0x3000000000000000) =
      debugWriteValue instruction value := by
    cases instruction <;> unfold debugWriteValue <;> bv_decide
  unfold cDebugWrite debugWrite
  rw [debugIndex]
  generalize index.extractLsb' 0 8 = n
  simp only [debugIndexBound, ne_eq, debugIndexParity, ite_not,
    natOfSlice _ (by decide : 8 ≤ 32), bits]
  by_cases h : n.toNat = reg
  · subst reg
    simp
  · simp [h, Ne.symm h]

theorem dbrWrite_matches (file : RegisterFile) (i : BitVec 32) (v : Word) (r : Nat) :
    cDbrWrite file i v r = debugWrite false file i v r := debugWrite_matches false file i v r

theorem ibrWrite_matches (file : RegisterFile) (i : BitVec 32) (v : Word) (r : Nat) :
    cIbrWrite file i v r = debugWrite true file i v r := debugWrite_matches true file i v r

theorem dahrReset_matches (file : RegisterFile) (reg : Nat) :
    cDahrReset file reg = localityReset file reg := by
  unfold localityReset cDahrReset
  simp only [Nat.lt_succ_iff]

theorem pkrRead_matches (file : RegisterFile) (index : BitVec 32) :
    cPkrRead file index = readProtectionKey file index.toNat := by
  unfold cPkrRead readProtectionKey
  simp only [BitVec.lt_def, natOfSlice _ (by decide : 32 ≤ 64)]
  rfl

theorem pkrIndexedRead_matches (file : RegisterFile) (index : Word) :
    cPkrIndexedRead file index = readIndexedKey file index := by
  unfold cPkrIndexedRead readIndexedKey readProtectionKey
  have h : index &&& 255 = (index.extractLsb' 0 8).zeroExtend 64 := by bv_decide
  simp only [h, BitVec.lt_def, natOfSlice _ (by decide : 8 ≤ 64)]
  rfl

theorem cpuidRead_matches (version features index : Word) :
    cCpuidRead version features index = cpuidRead version features index := by
  unfold cCpuidRead cpuidRead
  have h : index &&& 255 = (index.extractLsb' 0 8).zeroExtend 64 := by bv_decide
  rw [h, natOfSlice _ (by decide)]
  generalize (index.extractLsb' 0 8).toNat = n
  rcases n with _ | _ | _ | _ | _ | _ <;> rfl
