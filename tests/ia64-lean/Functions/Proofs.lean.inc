/- SPDX-License-Identifier: GPL-2.0-or-later -/

theorem lid_matches (id eid : Byte) : c_ia64_sapic_lid id eid = lid id eid := by
  unfold c_ia64_sapic_lid lid
  bv_decide

theorem rid_matches (rr : Word) : c_ia64_rr_rid rr = rid rr := by
  unfold c_ia64_rr_rid rid
  bv_decide

theorem physical_matches (addr : Word) : c_ia64_physical_address addr = physicalPayload addr := by
  unfold c_ia64_physical_address physicalPayload
  bv_decide

theorem bundle_matches (ip : Word) : c_ia64_ip_bundle_addr ip = bundleStart ip := by
  unfold c_ia64_ip_bundle_addr bundleStart
  bv_decide

theorem cpl_matches (psr : Word) : c_ia64_psr_cpl psr = currentPrivilege psr := by
  unfold c_ia64_psr_cpl currentPrivilege
  bv_decide

theorem rsc_matches (rsc : Word) : c_ia64_rsc_pl rsc = rsePrivilege rsc := by
  unfold c_ia64_rsc_pl rsePrivilege
  bv_decide

theorem ma_matches (pte : Word) : c_ia64_pte_ma pte = memoryAttribute pte := by
  unfold c_ia64_pte_ma memoryAttribute
  bv_decide

theorem ar_matches (pte : Word) : c_ia64_pte_ar pte = accessRights pte := by
  unfold c_ia64_pte_ar accessRights
  bv_decide

theorem pl_matches (pte : Word) : c_ia64_pte_pl pte = protectionLevel pte := by
  unfold c_ia64_pte_pl protectionLevel
  bv_decide

theorem region_matches (va : Word) : c_ia64_rr_index va = regionNumber va := by
  unfold c_ia64_rr_index regionNumber
  bv_decide

theorem vector_matches (v : Byte) : cVectorValid v = vectorAdmissible v := by
  decide +revert

theorem frame_matches (sof sol sor : BitVec 32) :
    cFrameValid sof sol sor = validFrameSize sof sol sor := by
  unfold cFrameValid validFrameSize
  bv_decide

theorem page_matches (s : BitVec 6) : cPageBytes (s.zeroExtend 64) = pageBytes s := by
  decide +revert

theorem pageDefined_matches (s : Word) (defined : s < 64) :
    cPageBytes s = pageBytes (s.truncate 6) := by
  have canonical : s = (s.truncate 6).zeroExtend 64 := by bv_decide
  conv => lhs; rw [canonical]
  exact page_matches (s.truncate 6)

theorem itir_matches (itir : Word) : cItirBytes itir = pageBytes (itirLogSize itir) := by
  unfold cItirBytes
  rw [show (itir >>> (2 : Word)) &&& 63 = (itirLogSize itir).zeroExtend 64 by
    unfold itirLogSize
    bv_decide]
  exact page_matches _

theorem gr_matches (value : Word) : cGrBytes value = pageBytes (itirLogSize value) :=
  itir_matches value

theorem pfs_matches (sof sol sor gr fr pr : Byte) (ec psr : Word) :
    cCurrentPfs sof sol sor gr fr pr ec psr = savedFrameBytes sof sol sor gr fr pr ec psr := by
  unfold cCurrentPfs frameMarkerC c_ia64_psr_cpl savedFrameBytes savedFrame
  bv_decide

theorem pfs_architectural (sof sol : BitVec 7) (sor : BitVec 4) (gr fr : BitVec 7) (pr : BitVec 6)
    (ec psr : Word) :
    cCurrentPfs (sof.zeroExtend 8) (sol.zeroExtend 8) (sor.zeroExtend 8) (gr.zeroExtend 8)
      (fr.zeroExtend 8) (pr.zeroExtend 8) ec psr = savedFrame (pr ++ fr ++ gr ++ sor ++ sol ++ sof) ec psr := by
  unfold cCurrentPfs frameMarkerC c_ia64_psr_cpl savedFrame
  bv_decide

theorem present_matches (pte : Word) : cEntryPresent pte = present pte := by
  unfold cEntryPresent present
  bv_decide

theorem narrow_rights (ar : BitVec 3) (pl cpl : BitVec 2) :
    cRights (ar.zeroExtend 8) (pl.zeroExtend 8) (cpl.zeroExtend 8) = permissions ar pl cpl := by
  decide +revert

theorem rights_matches (ar pl cpl : Byte) : cRights ar pl cpl = effectivePerm ar pl cpl := by
  unfold effectivePerm
  split
  next good =>
    have hp : (pl.truncate 2).zeroExtend 8 = pl := by bv_decide
    have hc : (cpl.truncate 2).zeroExtend 8 = cpl := by bv_decide
    have ha : ((ar.truncate 3).zeroExtend 8 &&& 7) = ar &&& 7 := by bv_decide
    have h : cRights ar pl cpl = cRights (ar.truncate 3 |>.zeroExtend 8) pl cpl := by
      unfold cRights
      rw [ha]
    rw [h]
    conv => lhs; rw [← hp, ← hc]
    exact narrow_rights _ _ _
  next bad =>
    have invalid : 3 < cpl ∨ 3 < pl := by bv_decide
    unfold cRights
    rw [if_pos invalid]

theorem ptePerm_matches (pte : Word) (cpl : Byte) : cPtePerm pte cpl = ptePerm pte cpl := by
  simp only [cPtePerm, ptePerm, present_matches, ar_matches, pl_matches, rights_matches]

theorem probe_matches (psr operand : Word) : cProbe psr operand = probePrivilege psr operand := by
  unfold cProbe probePrivilege
  rw [cpl_matches]
  bv_decide

theorem tagMatch_matches (valid : Byte) (size : Word) (entryRid queryRid : BitVec 32)
    (entryVa queryVa mask : Word) :
    cTagMatch valid size entryRid queryRid entryVa queryVa mask =
      tagMatch valid size entryRid queryRid entryVa queryVa mask := by
  unfold cTagMatch tagMatch
  bv_decide

theorem vpn_matches (size : Word) : cVpnMask size = vpnMask size := by
  unfold cVpnMask vpnMask
  bv_decide

theorem pageBase_matches (address size : Word) : cPageBase address size = pageBase address size := by
  unfold cPageBase pageBase vpnMask cVpnMask
  bv_decide

theorem bankTag_matches (reg : BitVec 32) : cBankTag reg = bankTag reg := by
  unfold cBankTag bankTag
  bv_decide

theorem tag_matches (lo hi : Word) (reg : BitVec 32) :
    cReadTag lo hi reg = tagged (hi ++ lo) reg := by
  unfold cReadTag tagged
  bv_decide

theorem nat_matches (lo hi : Word) (reg : BitVec 32) :
    cIsNat lo hi reg = tagged (hi ++ lo) reg := tag_matches lo hi reg

theorem integer_matches (lo hi : Word) (reg : BitVec 32) :
    cIsInteger lo hi reg = tagged (hi ++ lo) reg := tag_matches lo hi reg

theorem mark_matches (psr : Word) (live : Bool) (reg : BitVec 32) :
    cMarkFpWrite psr live reg = recordFpWrite psr live reg := by
  unfold cMarkFpWrite recordFpWrite
  by_cases h : 32 ≤ reg
  · have h1 : ¬ reg ≤ 1 := by bv_decide
    simp only [h, h1, if_true, if_false]
    rfl
  · by_cases h1 : reg ≤ 1
    · have h2 : ¬ 2 ≤ reg := by bv_decide
      simp only [h, h1, h2, if_true, if_false]
    · have h2 : 2 ≤ reg := by bv_decide
      simp only [h, h1, h2, if_true, if_false]
      rfl
