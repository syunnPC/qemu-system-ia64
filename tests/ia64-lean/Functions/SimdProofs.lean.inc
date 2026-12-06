/- SPDX-License-Identifier: GPL-2.0-or-later -/

private theorem distance_matches (a b : Byte) :
    (if b.zeroExtend 64 < a.zeroExtend 64 then a.zeroExtend 64 - b.zeroExtend 64
     else b.zeroExtend 64 - a.zeroExtend 64) = byteDistance a b := by
  unfold byteDistance
  bv_decide

private theorem byteLane_matches (a : Word) (i : Nat) (bound : i < 8) :
    cSimdLane a (BitVec.ofNat 32 i) 8 = (a.extractLsb' (i * 8) 8).zeroExtend 64 := by
  have choices : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 ∨ i = 4 ∨ i = 5 ∨ i = 6 ∨ i = 7 := by omega
  rcases choices with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;>
    unfold cSimdLane <;> bv_decide

private theorem halfLane_matches (a : Word) (i : Nat) (bound : i < 4) :
    cSimdLane a (BitVec.ofNat 32 i) 16 = (a.extractLsb' (i * 16) 16).zeroExtend 64 := by
  have choices : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 := by omega
  rcases choices with rfl | rfl | rfl | rfl <;> unfold cSimdLane <;> bv_decide

private theorem sadTerm_matches (a b : Word) (i : Nat) (bound : i < 8) :
    cSadTerm a b i = byteDistance (a.extractLsb' (i * 8) 8) (b.extractLsb' (i * 8) 8) := by
  unfold cSadTerm
  rw [byteLane_matches a i bound, byteLane_matches b i bound]
  exact distance_matches _ _

theorem sad1_matches (a b : Word) : cSad1 a b = sad1 a b := by
  unfold cSad1 sad1
  rw [show List.range 8 = [0,1,2,3,4,5,6,7] from rfl]
  simp only [List.foldl_cons, List.foldl_nil, sadTerm_matches a b 0 (by decide),
    sadTerm_matches a b 1 (by decide), sadTerm_matches a b 2 (by decide),
    sadTerm_matches a b 3 (by decide), sadTerm_matches a b 4 (by decide),
    sadTerm_matches a b 5 (by decide), sadTerm_matches a b 6 (by decide),
    sadTerm_matches a b 7 (by decide)]

private theorem first_matches (rank : Nat) (lanes : List Bool) :
    cFirstAt rank lanes = rank + (lanes.findIdx? id).getD lanes.length := by
  induction lanes generalizing rank with
  | nil => simp [cFirstAt]
  | cons head tail ih =>
    cases head
    · simp only [cFirstAt, Bool.false_eq_true, if_false, ih, List.findIdx?_cons, id_eq,
          List.length_cons]
      cases h : tail.findIdx? id <;> simp [h] <;> omega
    · simp [cFirstAt]

private theorem byteZero (a : Word) (i : Nat) (h : i < 8) :
    decide (cSimdLane a (BitVec.ofNat 32 i) 8 = 0) =
      decide (a.extractLsb' (i * 8) 8 = 0) := by
  rw [byteLane_matches a i h]
  apply decide_eq_decide.mpr
  generalize a.extractLsb' (i * 8) 8 = field
  bv_decide

private theorem halfZero (a : Word) (i : Nat) (h : i < 4) :
    decide (cSimdLane a (BitVec.ofNat 32 i) 16 = 0) =
      decide (a.extractLsb' (i * 16) 16 = 0) := by
  rw [halfLane_matches a i h]
  apply decide_eq_decide.mpr
  generalize a.extractLsb' (i * 16) 16 = field
  bv_decide

private theorem zeroByte_matches (a : Word) (descending : Bool) :
    cZeroScanLaneOrder 8 8 a descending = zeroByteScan a descending := by
  unfold cZeroScanLaneOrder zeroByteScan firstZero
  dsimp only
  rw [first_matches, Nat.zero_add]
  have forward :
      (List.range 8).map (fun i => decide (cSimdLane a (BitVec.ofNat 32 i) 8#32 = 0)) =
      (List.range 8).map (fun i => decide (a.extractLsb' (i * 8) 8 = 0)) := by
    apply List.map_congr_left
    intro i h
    exact byteZero a i (List.mem_range.mp h)
  cases descending
  · simp only [Bool.false_eq_true, if_false, forward]
  · simp only [if_true]
    rw [show (List.range 8).map (fun rank => 8 - 1 - rank) = (List.range 8).reverse by decide]
    rw [List.map_reverse, forward]

private theorem zeroHalf_matches (a : Word) (descending : Bool) :
    cZeroScanLaneOrder 16 4 a descending = zeroHalfwordScan a descending := by
  unfold cZeroScanLaneOrder zeroHalfwordScan firstZero
  dsimp only
  rw [first_matches, Nat.zero_add]
  have forward :
      (List.range 4).map (fun i => decide (cSimdLane a (BitVec.ofNat 32 i) 16#32 = 0)) =
      (List.range 4).map (fun i => decide (a.extractLsb' (i * 16) 16 = 0)) := by
    apply List.map_congr_left
    intro i h
    exact halfZero a i (List.mem_range.mp h)
  cases descending
  · simp only [Bool.false_eq_true, if_false, forward]
  · simp only [if_true]
    rw [show (List.range 4).map (fun rank => 4 - 1 - rank) = (List.range 4).reverse by decide]
    rw [List.map_reverse, forward]

theorem zeroScan_matches (selector : BitVec 32) (a : Word) :
    cZeroScan selector a = zeroScan selector a := by
  unfold cZeroScan zeroScan
  by_cases first : selector = 0
  · subst selector
    exact zeroByte_matches a true
  · by_cases second : selector = 1
    · subst selector
      exact zeroByte_matches a false
    · have wide : ¬ selector ≤ 1 := by bv_decide
      simp only [first, second, wide, if_false, false_or]
      exact zeroHalf_matches a _

private theorem byteMux_matches (value : Word) (selector : BitVec 4) :
    cByteMux value selector.toNat = byteMux value selector.toNat := by
  have bound := selector.isLt
  generalize selector.toNat = k at *
  have choices : k = 0 ∨ k = 1 ∨ k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 ∨
      k = 8 ∨ k = 9 ∨ k = 10 ∨ k = 11 ∨ k = 12 ∨ k = 13 ∨ k = 14 ∨ k = 15 := by omega
  rcases choices with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl |
      rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl
  all_goals
    unfold cByteMux byteMux cMuxTable cSimdLane
    simp only [show List.range 8 = [0,1,2,3,4,5,6,7] from rfl, List.foldl_cons, List.foldl_nil]
    bv_decide

private theorem halfMux_matches (value : Word) (p : BitVec 32) :
    cHalfwordMux value p = halfwordMux value p := by
  unfold cHalfwordMux halfwordMux selectedHalfword cSimdLane
  simp only [show List.range 4 = [0,1,2,3] from rfl, List.foldl_cons, List.foldl_nil]
  bv_decide

theorem mux_matches (op : BitVec 32) (value : Word) (p : BitVec 32) :
    cMux op value p = packedMux op value p := by
  unfold cMux packedMux
  split
  · have index : p &&& 15 = (p.extractLsb' 0 4).zeroExtend 32 := by bv_decide
    rw [index, natOfSlice _ (by decide)]
    exact byteMux_matches _ _
  · exact halfMux_matches _ _

private theorem compare8_matches (gt : Bool) (a b : Word) :
    cCmpLanes 8 gt a b = bytesPacked (fun i =>
      compareLane gt (a.extractLsb' (i * 8) 8) (b.extractLsb' (i * 8) 8)) := by
  cases gt <;> unfold cCmpLanes cPackLanes bytesPacked compareLane cSignedSimdLane cSimdLane
  all_goals
    simp only [show List.range (64 / 8) = [0,1,2,3,4,5,6,7] from rfl, List.foldl_cons, List.foldl_nil]
    bv_decide

private theorem compare16_matches (gt : Bool) (a b : Word) :
    cCmpLanes 16 gt a b = halfwordsPacked (fun i =>
      compareLane gt (a.extractLsb' (i * 16) 16) (b.extractLsb' (i * 16) 16)) := by
  cases gt <;> unfold cCmpLanes cPackLanes halfwordsPacked compareLane cSignedSimdLane cSimdLane
  all_goals
    simp only [show List.range (64 / 16) = [0,1,2,3] from rfl, List.foldl_cons, List.foldl_nil]
    bv_decide

private theorem compare32_matches (gt : Bool) (a b : Word) :
    cCmpLanes 32 gt a b = wordsPacked (fun i =>
      compareLane gt (a.extractLsb' (i * 32) 32) (b.extractLsb' (i * 32) 32)) := by
  cases gt <;> unfold cCmpLanes cPackLanes wordsPacked compareLane cSignedSimdLane cSimdLane
  all_goals
    simp only [show List.range (64 / 32) = [0,1] from rfl, List.foldl_cons, List.foldl_nil]
    bv_decide

theorem pcmp_matches (op : BitVec 32) (a b : Word) :
    cPcmp op a b = comparePacked op a b := by
  unfold cPcmp comparePacked
  have narrow : (op = 0 ∨ op = 1) ↔ op < 2 := by bv_decide
  have middle : ¬ op < 2 → ((op = 2 ∨ op = 3) ↔ op < 4) := by bv_decide
  have odd : decide (op &&& 1 ≠ 0) = op.getLsbD 0 := by bv_decide
  simp only [narrow, odd]
  split
  · exact compare8_matches _ _ _
  · rename_i beyond
    simp only [middle beyond]
    split
    · exact compare16_matches _ _ _
    · exact compare32_matches _ _ _

private theorem byteExtreme_matches (max : Bool) (a b : Word) :
    cExtremeLanes 8 max a b = bytesPacked (fun i =>
      byteExtremum max (a.extractLsb' (i * 8) 8) (b.extractLsb' (i * 8) 8)) := by
  cases max <;> unfold cExtremeLanes cPackLanes bytesPacked byteExtremum cSignedSimdLane cSimdLane
  all_goals
    simp only [show List.range (64 / 8) = [0,1,2,3,4,5,6,7] from rfl, List.foldl_cons, List.foldl_nil]
    bv_decide

private theorem halfExtreme_matches (max : Bool) (a b : Word) :
    cExtremeLanes 16 max a b = halfwordsPacked (fun i =>
      halfwordExtremum max (a.extractLsb' (i * 16) 16) (b.extractLsb' (i * 16) 16)) := by
  cases max <;> unfold cExtremeLanes cPackLanes halfwordsPacked halfwordExtremum cSignedSimdLane cSimdLane
  all_goals
    simp only [show List.range (64 / 16) = [0,1,2,3] from rfl, List.foldl_cons, List.foldl_nil]
    bv_decide

theorem pminmax_matches (op : BitVec 32) (a b : Word) :
    cPminmax op a b = extremumPacked op a b := by
  unfold cPminmax extremumPacked
  have narrow : op ≤ 1 ↔ op < 2 := by bv_decide
  simp only [narrow]
  split
  · exact byteExtreme_matches _ _ _
  · exact halfExtreme_matches _ _ _
