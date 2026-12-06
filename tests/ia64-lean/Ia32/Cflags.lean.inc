/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

private theorem ia32InitialNotRelative (cluster : BitVec 8) (parallel icount : BitVec 1) :
    cIa32PCRelative (cIa32InitialCflags cluster parallel icount) = 0 := by
  dsimp only [cIa32PCRelative, cIa32InitialCflags]
  bv_decide

private theorem ia32CurrentNotRelative (base : BitVec 32) (step one logging : BitVec 1)
    (valid : cIa32PCRelative base = 0) :
    cIa32PCRelative (cIa32CurrentCflags base step one logging) = 0 := by
  dsimp only [cIa32PCRelative, cIa32CurrentCflags] at *
  bv_decide

private theorem ia32RetryNotRelative (base : BitVec 32) (reason : BitVec 3) (count : BitVec 16)
    (valid : cIa32PCRelative base = 0) :
    cIa32PCRelative (cIa32RetryCflags base reason count) = 0 := by
  dsimp only [cIa32PCRelative, cIa32RetryCflags] at *
  bv_decide

/-- The ordinary IA-64 TCG cflags constructors and their retry overrides.
The signed -1 retry sentinel selects the current flags before TB creation. -/
inductive Ia32TBCflags : BitVec 32 → Prop
  | initial (cluster : BitVec 8) (parallel icount : BitVec 1) :
      Ia32TBCflags (cIa32InitialCflags cluster parallel icount)
  | current (base : BitVec 32) (step one logging : BitVec 1) :
      Ia32TBCflags base → Ia32TBCflags (cIa32CurrentCflags base step one logging)
  | retry (base : BitVec 32) (reason : BitVec 3) (count : BitVec 16) :
      Ia32TBCflags base → Ia32TBCflags (cIa32RetryCflags base reason count)

theorem ia32TBCflagsNotRelative (flags : BitVec 32) (reachable : Ia32TBCflags flags) :
    cIa32PCRelative flags = 0 := by
  induction reachable with
  | initial => exact ia32InitialNotRelative _ _ _
  | current _ _ _ _ _ ih => exact ia32CurrentNotRelative _ _ _ _ ih
  | retry _ _ _ _ ih => exact ia32RetryNotRelative _ _ _ ih

def withIa32TBCflags (location : FlagContext) (flags : BitVec 32) : FlagContext :=
  {location with pcRelative := (cIa32PCRelative flags).getLsbD 0}

theorem ia32TBCflagsContext (location : FlagContext) (flags : BitVec 32)
    (reachable : Ia32TBCflags flags) :
    (withIa32TBCflags location flags).pcRelative = false := by
  simp [withIa32TBCflags, ia32TBCflagsNotRelative flags reachable]

end IA64.IA32Logic

namespace IA64.IA32Logic

private theorem declaredInstructionLengthsBound (lengths : List Nat)
    (bytes : ∀ length ∈ lengths, length ≤ 15) :
    lengths.sum ≤ 15 * lengths.length := by
  induction lengths with
  | nil => simp
  | cons head tail ih =>
    have headFits := bytes head (by simp)
    have tailFits := ih (fun len found => bytes len (by simp [found]))
    simp only [List.sum_cons, List.length_cons]
    omega

private theorem ia32SavedPcAdvance (initial : BitVec 32) (within : BitVec 16) :
    initial.zeroExtend 64 + within.zeroExtend 64 ≠ (0xffffffffffffffff : BitVec 64) := by
  bv_decide

def ia32SavedPc (initial : BitVec 32) (lengths : List Nat) : BitVec 64 :=
  initial.zeroExtend 64 + BitVec.ofNat 64 lengths.sum

theorem ia32SequentialSavedPc (initial : BitVec 32) (lengths : List Nat)
    (bytes : ∀ length ∈ lengths, length ≤ 15) (count : lengths.length ≤ 512) :
    ia32SavedPc initial lengths ≠ -1 := by
  have total := declaredInstructionLengthsBound lengths bytes
  have fits : lengths.sum < 2 ^ 16 := by omega
  have width : BitVec.ofNat 64 lengths.sum = (BitVec.ofNat 16 lengths.sum).zeroExtend 64 := by
    apply BitVec.eq_of_toNat_eq
    simp [Nat.mod_eq_of_lt fits]
  rw [ia32SavedPc, width]
  exact ia32SavedPcAdvance _ _

end IA64.IA32Logic

namespace IA64.IA32Logic

theorem ia32CanChain_matches (cflags flags : BitVec 32) :
    (cIa32CanChain cflags flags).getLsbD 0 =
      !(cflags.getLsbD 9 || flags.getLsbD 16 || flags.getLsbD 8 || flags.getLsbD 3) := by
  dsimp only [cIa32CanChain]
  bv_decide

theorem ia32SameTBPage_matches (start destination : BitVec 64) :
    (cIa32SameTBPage start destination).getLsbD 0 =
      (start.extractLsb' 12 52 == destination.extractLsb' 12 52) := by
  dsimp only [cIa32SameTBPage]
  bv_decide

theorem ia32NoGotoTb_matches (cflags : BitVec 32) :
    (cIa32NoGotoTb cflags).getLsbD 0 = cflags.getLsbD 9 := by
  dsimp only [cIa32NoGotoTb]
  bv_decide

theorem ia32NoGotoPtr_matches (cflags : BitVec 32) :
    (cIa32NoGotoPtr cflags).getLsbD 0 = cflags.getLsbD 10 := by
  dsimp only [cIa32NoGotoPtr]
  bv_decide

end IA64.IA32Logic
