/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace NativePredicateMaskEmission

abbrev Word := BitVec 64

noncomputable def sparseIndices (mask : Word) : List Nat :=
  if zero : mask = 0 then []
  else
    let least := Classical.choose (NativeRegisters.existsLowBit mask zero)
    least.toNat :: sparseIndices (mask &&& (mask - 1))
termination_by mask.toNat
decreasing_by
  exact NativeRegisters.clearLowBit_decreases _ _
    (Classical.choose_spec (NativeRegisters.existsLowBit mask zero))

private theorem bitAt (mask index : Word) :
    ((mask >>> index) &&& 1) = if mask.getLsbD index.toNat then 1 else 0 :=
  NativeRegisters.bit_eq mask index.toNat

private theorem setAt (mask index : Word) (least : NativeRegisters.lowBit mask index) :
    mask.getLsbD index.toNat = true := by
  have h := least.2.1
  rw [bitAt] at h
  cases eq : mask.getLsbD index.toNat <;> simp_all

private theorem zeroBelow (mask index : Word) (least : NativeRegisters.lowBit mask index)
    (j : Nat) (below : j < index.toNat) : mask.getLsbD j = false := by
  let bit := BitVec.ofNat 64 j
  have bound := least.1
  have no := least.2.2
  have small : j < 64 := by
    have h : index.toNat < 64 := BitVec.lt_def.mp bound
    omega
  have rep : bit.toNat = j := by
    simp [bit, BitVec.toNat_ofNat, Nat.mod_eq_of_lt (show j < 2^64 by omega)]
  have earlier : bit < index := (BitVec.lt_def.mpr (by rw [rep]; exact below))
  have lowerBits := NativeRegisters.lowerMask_get index bit bound
  rw [bitAt, rep, if_pos earlier] at lowerBits
  have one : (((1 : Word) <<< index) - 1).getLsbD j = true := by
    cases present : (((1 : Word) <<< index) - 1).getLsbD j <;> simp_all
  have both := congrArg (fun w : Word => w.getLsbD j) no
  dsimp only at both
  rw [BitVec.getLsbD_and, one, Bool.and_true] at both
  change mask.getLsbD j = (0#64).getLsbD j at both
  rw [BitVec.getLsbD_zero] at both
  exact both

private theorem removedBit (mask index : Word) (least : NativeRegisters.lowBit mask index)
    (j : Nat) :
    (mask &&& (mask - 1)).getLsbD j = true ↔ j ≠ index.toNat ∧ mask.getLsbD j = true := by
  by_cases included : j < 64
  · let bit := BitVec.ofNat 64 j
    have rep : bit.toNat = j := by
      simp [bit, BitVec.toNat_ofNat, Nat.mod_eq_of_lt (show j < 2^64 by omega)]
    have comparison : bit = index ↔ j = index.toNat := by
      constructor
      · intro h
        rw [← rep, h]
      · intro h
        apply BitVec.eq_of_toNat_eq
        exact rep.trans h
    have high := NativeRegisters.clearLowBit_get mask index bit least
    rw [bitAt, bitAt, rep] at high
    by_cases same : j = index.toNat
    · rw [if_pos (comparison.mpr same)] at high
      cases after : (mask &&& (mask - 1)).getLsbD j <;> simp_all
    · rw [if_neg (fun h => same (comparison.mp h))] at high
      cases original : mask.getLsbD j <;>
        cases after : (mask &&& (mask - 1)).getLsbD j <;> simp_all
  · have bound : 64 ≤ j := by omega
    simp [BitVec.getLsbD_ge _ _ bound]

theorem sparseIndices_exact (mask : Word) :
    (sparseIndices mask).Pairwise (· < ·) ∧
      ∀ index, index ∈ sparseIndices mask ↔ mask.getLsbD index = true := by
  generalize size : mask.toNat = n
  induction n using Nat.strongRecOn generalizing mask with
  | ind n ih =>
    rw [sparseIndices]
    by_cases zero : mask = 0
    · simp [zero]
    · simp only [dif_neg zero]
      let least := Classical.choose (NativeRegisters.existsLowBit mask zero)
      have leastSpec : NativeRegisters.lowBit mask least :=
        Classical.choose_spec (NativeRegisters.existsLowBit mask zero)
      change (least.toNat :: sparseIndices (mask &&& (mask - 1))).Pairwise (· < ·) ∧
        ∀ i, i ∈ least.toNat :: sparseIndices (mask &&& (mask - 1)) ↔ mask.getLsbD i = true
      have less := BitVec.lt_def.mp (NativeRegisters.clearLowBit_decreases _ _ leastSpec)
      rw [size] at less
      obtain ⟨ordered, members⟩ := ih _ less (mask &&& (mask - 1)) rfl
      refine ⟨List.pairwise_cons.mpr ⟨?_, ordered⟩, ?_⟩
      · intro j occurs
        have present := (removedBit _ _ leastSpec j).mp ((members j).mp occurs)
        by_cases earlier : j < least.toNat
        · rw [zeroBelow _ _ leastSpec j earlier] at present
          simp at present
        · omega
      · intro j
        rw [List.mem_cons, members, removedBit _ _ leastSpec]
        by_cases same : j = least.toNat
        · subst j
          simp [setAt _ _ leastSpec]
        · simp [same]

noncomputable def expectedIndices (mask : Word) : List Nat :=
  (List.range 64).filter mask.getLsbD

private theorem orderedByMembers (xs ys : List Nat) (left : xs.Pairwise (· < ·))
    (right : ys.Pairwise (· < ·)) (same : ∀ i, i ∈ xs ↔ i ∈ ys) : xs = ys := by
  induction xs generalizing ys with
  | nil =>
    cases ys with
    | nil => rfl
    | cons head _ =>
      have impossible := (same head).mpr List.mem_cons_self
      simp at impossible
  | cons head tail ih =>
    cases ys with
    | nil =>
      have impossible := (same head).mp List.mem_cons_self
      simp at impossible
    | cons other rest =>
      have headIn := (same head).mp List.mem_cons_self
      have otherIn := (same other).mpr List.mem_cons_self
      have ahead := (List.pairwise_cons.mp left).1
      have before := (List.pairwise_cons.mp right).1
      have eq : head = other := by
        simp only [List.mem_cons] at headIn otherIn
        rcases headIn with equal | later
        · exact equal
        rcases otherIn with equal | later'
        · exact equal.symm
        have one := before head later
        have two := ahead other later'
        omega
      subst other
      have next (i : Nat) : i ∈ tail ↔ i ∈ rest := by
        constructor
        · intro occurs
          have different := Nat.ne_of_gt (ahead i occurs)
          exact (List.mem_cons.mp ((same i).mp (List.mem_cons_of_mem _ occurs))).resolve_left different
        · intro occurs
          have different := Nat.ne_of_gt (before i occurs)
          exact (List.mem_cons.mp ((same i).mpr (List.mem_cons_of_mem _ occurs))).resolve_left different
      exact congrArg (List.cons head) (ih rest (List.pairwise_cons.mp left).2
        (List.pairwise_cons.mp right).2 next)

theorem ascendingIndices (mask : Word) : sparseIndices mask = expectedIndices mask := by
  obtain ⟨cSort, cMem⟩ := sparseIndices_exact mask
  have refSort : (expectedIndices mask).Pairwise (· < ·) :=
    List.Pairwise.filter _ List.pairwise_lt_range
  apply orderedByMembers _ _ cSort refSort
  intro i
  rw [cMem]
  simp only [expectedIndices, List.mem_filter, List.mem_range]
  constructor
  · intro set
    exact ⟨by
      by_cases lt : i < 64
      · exact lt
      · rw [BitVec.getLsbD_ge _ _ (by omega)] at set; contradiction, set⟩
  · exact And.right

end NativePredicateMaskEmission
