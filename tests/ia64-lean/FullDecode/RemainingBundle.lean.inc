/- SPDX-License-Identifier: GPL-2.0-or-later -/

def remainingBundle
    (single : UnitCode → Slot → Word → BitVec 8 → Observation)
    (low high address : Word) (index : BitVec 2) : Observation :=
  let code := templateBits low
  if validTemplate code = true ∧ index < 3 ∧ ¬ ((code = 4 ∨ code = 5) ∧ index = 1) then
    single (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index)
      (slotBits low high index) address (index.zeroExtend 8)
  else 0

def RemainingBundleContract
    (single : UnitCode → Slot → Word → BitVec 8 → Observation)
    (paired : BitVec 5 → Slot → Slot → Slot → Word → Observation)
    (expected : UnitCode → Slot → Word → BitVec 8 → Observation) : Prop :=
  ∀ low high address index, cBundle single paired low high address index =
    remainingBundle expected low high address index

theorem remainingBundle_matches
    (single : UnitCode → Slot → Word → BitVec 8 → Observation)
    (paired : BitVec 5 → Slot → Slot → Slot → Word → Observation)
    (expected : UnitCode → Slot → Word → BitVec 8 → Observation)
    (singleMatches : ∀ unit raw address slot, single unit raw address slot =
        expected unit raw address slot)
    (pairAbsent : ∀ code l m x address, (code = 4 ∨ code = 5) →
      paired code l m x address = 0)
    (noX : ∀ raw address slot, expected xUnit raw address slot = 0) :
    RemainingBundleContract single paired expected := by
  intro low high address index
  have template_eq : (cTemplate low).setWidth 5 = templateBits low := by
    rw [bundleTemplate_matches]
    simp
  have slot_eq (n : BitVec 2) : (cSlot low high n).setWidth 41 = slotBits low high n := by
    rw [bundleSlot_matches]
    simp
  dsimp only [cBundle, remainingBundle]
  rw [template_eq, definedTemplate_matches]
  simp only [slot_eq, slotUnit_matches]
  by_cases valid : validTemplate (templateBits low) = true ∧ index < 3
  · simp only [valid.1, valid.2, true_and, and_true, if_true]
    split
    · rename_i isPair
      exact pairAbsent _ _ _ _ _ isPair.1
    · rename_i ordinary
      split
      · rename_i skipped
        have xSlot : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
            (templateBits low) index = xUnit := by
          rcases skipped.1 with h | h <;> rw [h, skipped.2.1] <;> rfl
        rw [xSlot, noX]
      · apply singleMatches
  · have invalid : ¬(validTemplate (templateBits low) = true ∧ index < 3 ∧
        ¬((templateBits low = 4 ∨ templateBits low = 5) ∧ index = 1)) :=
      fun h => valid ⟨h.1, h.2.1⟩
    simp only [valid, invalid, if_false]

def expectedBreakBundle
    (normal : UnitCode → Slot → Word → BitVec 8 → Observation)
    (long : Slot → Word → Observation)
    (low high address : Word) (index : BitVec 2) : Observation :=
  let code := templateBits low
  if validTemplate code = true ∧ index < 3 then
    if code = 4 ∨ code = 5 then
      if index = 1 then long (slotBits low high 2) address
      else if index = 2 then 0
      else normal (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index)
        (slotBits low high index) address (index.zeroExtend 8)
    else normal (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index)
      (slotBits low high index) address (index.zeroExtend 8)
  else 0

def BreakBundleContract
    (single : UnitCode → Slot → Word → BitVec 8 → Observation)
    (paired : BitVec 5 → Slot → Slot → Slot → Word → Observation)
    (normal : UnitCode → Slot → Word → BitVec 8 → Observation)
    (long : Slot → Word → Observation) : Prop :=
  ∀ low high address index, cBundle single paired low high address index =
    expectedBreakBundle normal long low high address index

theorem breakBundle_matches
    (single : UnitCode → Slot → Word → BitVec 8 → Observation)
    (paired : BitVec 5 → Slot → Slot → Slot → Word → Observation)
    (normal : UnitCode → Slot → Word → BitVec 8 → Observation)
    (long : Slot → Word → Observation)
    (singleMatches : ∀ unit raw address slot, single unit raw address slot =
        normal unit raw address slot)
    (pairMatches : ∀ code l m x address, (code = 4 ∨ code = 5) →
        paired code l m x address = long x address)
    (tailMatches : ∀ code l m x address, (code = 4 ∨ code = 5) →
      cPairSkip code l m x address = true ∨ normal xUnit x address 2 = 0) :
    BreakBundleContract single paired normal long := by
  intro low high address index
  have template_eq : (cTemplate low).setWidth 5 = templateBits low := by
    rw [bundleTemplate_matches]
    simp
  have slot_eq (n : BitVec 2) : (cSlot low high n).setWidth 41 = slotBits low high n := by
    rw [bundleSlot_matches]
    simp
  dsimp only [cBundle, expectedBreakBundle]
  rw [template_eq, definedTemplate_matches]
  simp only [slot_eq, slotUnit_matches]
  split <;> rename_i valid
  · by_cases mlx : templateBits low = 4 ∨ templateBits low = 5
    · by_cases xslot : index = 2
      · subst index
        have xunit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
            (templateBits low) 2 = xUnit := by
          rcases mlx with h | h <;> rw [h] <;> rfl
        have other : (2 : BitVec 2) ≠ 1 := by decide
        rcases tailMatches _ (slotBits low high 1) (slotBits low high 0)
            (slotBits low high 2) address mlx with skipped | absent
        · simp only [mlx, other, skipped, true_and, and_true, if_true, if_false]
        · simp only [mlx, other, singleMatches, xunit, true_and, and_true, if_true, if_false]
          split
          · rfl
          · exact absent
      · by_cases lslot : index = 1
        · subst index
          simpa only [mlx, true_and, and_true, if_true] using pairMatches _
            (slotBits low high 1) (slotBits low high 0) (slotBits low high 2) address mlx
        · simp only [mlx, lslot, xslot, singleMatches, true_and, false_and, if_true, if_false]
    · simp only [mlx, singleMatches, false_and, if_false]
  · rfl
