/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- The backing-store payload occupies positions 0 through 62 of each
-- 64-word collection. Position 63 is its collection word.
def preservedCollections (phase preserved : Nat) : Nat :=
  (phase + preserved) / 63

def phaseAfterCall (phase preserved : Nat) : Nat :=
  (phase + preserved) % 63

theorem physicalPhaseAfterCall (phase preserved : Nat) :
    (phase + preserved + preservedCollections phase preserved) % 64 =
      phaseAfterCall phase preserved := by
  unfold preservedCollections phaseAfterCall
  have div := Nat.mod_add_div (phase + preserved) 63
  omega

theorem restoredCollectionCount (phase preserved : Nat) (payload : phase < 63) :
    (62 - phaseAfterCall phase preserved + preserved) / 63 =
      preservedCollections phase preserved := by
  unfold phaseAfterCall preservedCollections
  have div := Nat.mod_add_div (phase + preserved) 63
  have phaseBound := Nat.mod_lt (phase + preserved) (by decide : 0 < 63)
  omega

end FunctionSpec

namespace FunctionImplementation

open FunctionSpec

structure ResidentCounts where
  sof : Int
  invalid : Int
  clean : Int
  dirty : Int
  dirtyNat : Int
  deriving DecidableEq

def cAfterCall (s : ResidentCounts) (preserved collections : Int) : ResidentCounts :=
  { s with
    sof := if preserved < s.sof then s.sof - preserved else 0
    dirty := if preserved = 0 then s.dirty else s.dirty + preserved
    dirtyNat := if preserved = 0 then s.dirtyNat else s.dirtyNat + collections }

-- The successful dirty-resident branch of restore_frame, followed by the
-- initial no-load guard in complete_frame_loads. Other partitions take a
-- separate path with their own restart state.
def cAfterResidentPop (saved : ResidentCounts) (s : ResidentCounts)
    (preserved collections : Int) : Option ResidentCounts :=
  let growth := saved.sof - preserved - s.sof
  if growth > s.invalid + s.clean ∨ growth > s.invalid ∨ s.dirty < preserved then none
  else
    let dirty := s.dirty - preserved
    let dirtyNat := s.dirtyNat - collections
    if 0 ≤ dirty ∧ 0 ≤ dirtyNat then
      some { s with sof := saved.sof, invalid := s.invalid - growth,
                    dirty := dirty, dirtyNat := dirtyNat }
    else none

theorem directStackedResidentCounts (s : ResidentCounts) (phase preserved : Nat)
    (within : (preserved : Int) ≤ s.sof) (invalid : 0 ≤ s.invalid)
    (clean : 0 ≤ s.clean) (dirty : 0 ≤ s.dirty) (nat : 0 ≤ s.dirtyNat)
    (_partitions : s.sof + s.invalid + s.clean + s.dirty = 96) (_natBound : s.dirtyNat ≤ 2)
    (payload : phase < 63) :
    cAfterResidentPop s (cAfterCall s (preserved : Int) (preservedCollections phase preserved))
      (preserved : Int) ((62 - phaseAfterCall phase preserved + preserved) / 63 : Nat) = some s := by
  rw [restoredCollectionCount phase preserved payload]
  have sof : (if (preserved : Int) < s.sof then s.sof - preserved else 0) = s.sof - preserved := by
    split <;> omega
  have dirtyAfter : (if (preserved : Int) = 0 then s.dirty else s.dirty + preserved) =
      s.dirty + preserved := by split <;> omega
  have natAfter : (if (preserved : Int) = 0 then s.dirtyNat
      else s.dirtyNat + (preservedCollections phase preserved : Int)) =
        s.dirtyNat + (preservedCollections phase preserved : Int) := by
    split
    · rename_i zero
      have p : preserved = 0 := by omega
      subst preserved
      have zero : preservedCollections phase 0 = 0 := by unfold preservedCollections; omega
      simp [zero]
    · rfl
  unfold cAfterResidentPop cAfterCall
  simp only [sof, dirtyAfter, natAfter]
  have growth : s.sof - (preserved : Int) - (s.sof - preserved) = 0 := by omega
  have minusDirty : s.dirty + (preserved : Int) - preserved = s.dirty := by omega
  have minusNat : s.dirtyNat + (preservedCollections phase preserved : Int) -
      (preservedCollections phase preserved : Int) = s.dirtyNat := by omega
  have fits : ¬ (0 > s.invalid + s.clean ∨ 0 > s.invalid ∨
      s.dirty + (preserved : Int) < preserved) := by omega
  simp only [growth, fits, if_false, minusDirty, minusNat, dirty, nat, true_and, if_true,
    Int.sub_zero]

-- A direct stacked invocation reaches the shared default, requests a
-- caller-frame pop and takes the no-load path while its frame stays resident.
theorem residentStackedDefault (index : Word) (regs : RegisterFile) (tags : BitVec 128)
    (s : ResidentCounts) (phase preserved : Nat)
    (optional : index ∈ stackedDefaultIndices)
    (within : (preserved : Int) ≤ s.sof) (invalid : 0 ≤ s.invalid)
    (clean : 0 ≤ s.clean) (dirty : 0 ≤ s.dirty) (nat : 0 ≤ s.dirtyNat)
    (partitions : s.sof + s.invalid + s.clean + s.dirty = 96) (natBound : s.dirtyNat ≤ 2)
    (payload : phase < 63) :
    cPalRoutesDefault index = true ∧ cPalPopsFrame index = true ∧
    cPalUnsupported regs = unsupportedResults regs ∧
    cPalClearsTags tags = defaultStatusTags tags ∧
    cAfterResidentPop s (cAfterCall s (preserved : Int) (preservedCollections phase preserved))
      (preserved : Int) ((62 - phaseAfterCall phase preserved + preserved) / 63 : Nat) = some s :=
  ⟨(stackedDefaultRoute index optional).1, (stackedDefaultRoute index optional).2,
    funext (palUnsupported_matches regs), palTags_matches tags,
    directStackedResidentCounts s phase preserved within invalid clean dirty nat partitions
      natBound payload⟩

end FunctionImplementation
