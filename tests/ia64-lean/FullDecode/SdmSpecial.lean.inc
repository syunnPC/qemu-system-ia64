/- SPDX-License-Identifier: GPL-2.0-or-later -/

def sdmPairBundle (row : InstructionRow) (pair : Slot → Slot → Word → Observation) :
    FormDecoder :=
  fun low high address index =>
    let code := templateBits low
    if validTemplate code = true ∧ index < 3 then
      if (code = 4 ∨ code = 5) ∧ index = 1 then
        pair (slotBits low high 1) (slotBits low high 2) address
      else if (code = 4 ∨ code = 5) ∧ index = 2 then 0
      else row (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index)
        (slotBits low high index) address (index.zeroExtend 8)
    else 0

theorem sdmRowOfLayout
    (single : InstructionRow)
    (paired : BitVec 5 → Slot → Slot → Slot → Word → Observation)
    (keep : Observation → Bool)
    (row : InstructionRow) (pair : Slot → Slot → Word → Observation)
    (short : ∀ unit raw address slot,
      (let decoded := single unit raw address slot
       if keep decoded then decoded else 0) = row unit raw address slot)
    (long : ∀ code l m x address, (code = 4 ∨ code = 5) →
      (let decoded := paired code l m x address
       if keep decoded then decoded else 0) = pair l x address)
    (soloX : ∀ code l m x address, (code = 4 ∨ code = 5) →
      cPairSkip code l m x address = false →
      (let decoded := single xUnit x address 2
       if keep decoded then decoded else 0) = 0)
    (low high address : Word) (index : BitVec 2) :
    sdmRowView (cBundle single paired) keep low high address index =
      sdmPairBundle row pair low high address index := by
  have template_eq : (cTemplate low).setWidth 5 = templateBits low := by
    rw [bundleTemplate_matches]
    simp
  have slot_eq (n : BitVec 2) : (cSlot low high n).setWidth 41 = slotBits low high n := by
    rw [bundleSlot_matches]
    simp
  dsimp only [sdmRowView, cBundle, sdmPairBundle]
  rw [template_eq, definedTemplate_matches]
  simp only [slot_eq, slotUnit_matches]
  split
  · split <;> rename_i pairSlot
    · exact long _ _ _ _ _ pairSlot.1
    · by_cases atX : (templateBits low = 4 ∨ templateBits low = 5) ∧ index = 2
      · rw [if_pos atX, atX.2]
        have isX : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
            (templateBits low) 2 = xUnit := by
          rcases atX.1 with code | code <;> rw [code] <;> rfl
        cases skipped : cPairSkip (templateBits low) (slotBits low high 1)
            (slotBits low high 0) (slotBits low high 2) address
        · simp only [atX.1, atX.2, skipped, Bool.false_eq_true, and_false, ite_false, isX]
          exact soloX _ _ _ _ _ atX.1 skipped
        · simp only [atX.1, atX.2, skipped, and_self, if_true, ite_self]
      · have noSourceSkip : ¬((templateBits low = 4 ∨ templateBits low = 5) ∧ index = 2 ∧
            cPairSkip (templateBits low) (slotBits low high 1) (slotBits low high 0)
              (slotBits low high 2) address = true) := fun h => atX ⟨h.1, h.2.1⟩
        rw [if_neg atX, if_neg noSourceSkip]
        apply short
  · split <;> rfl

def sdmUnitView (unit : UnitCode) (decoded : Observation) : Bool :=
  decoded.extractLsb' 362 32 == unit.zeroExtend 32

def sdmAssignedNop (unit : UnitCode) (decoded : Observation) : Bool :=
  sdmUnitView unit decoded && decoded.extractLsb' 50 32 == 0

def sdmShortImmediate (raw : Slot) : BitVec 21 :=
  raw.extractLsb' 36 1 ++ raw.extractLsb' 6 20
