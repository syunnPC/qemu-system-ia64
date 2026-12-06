/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- SDM Vol. 2 §4.1.1.7 Table 4-5 and PAL_VM_PAGE_SIZE, p. 2:467.
def requiredInsertablePageShifts : List Nat := [12,13,14,16,18,20,22,24,26,28]
def requiredPurgeablePageShifts : List Nat := requiredInsertablePageShifts ++ [32]

def pageMask (shifts : List Nat) : Word :=
  (List.range 64).foldl (fun word bit =>
    if shifts.contains bit then word ||| ((1 : Word) <<< bit) else word) 0

def advertisedInsertable (firstGeneration : Bool) : List Nat :=
  if firstGeneration then requiredInsertablePageShifts else requiredInsertablePageShifts ++ [30,32]

def advertisedPurgeable (firstGeneration : Bool) : List Nat :=
  if firstGeneration then requiredPurgeablePageShifts else requiredInsertablePageShifts ++ [30,32]

def vmPageSizeResult (file : RegisterFile) (firstGeneration : Bool) : RegisterFile :=
  queryResult file (pageMask (advertisedInsertable firstGeneration))
    (pageMask (advertisedPurgeable firstGeneration)) 0

end FunctionSpec

namespace FunctionImplementation
open FunctionSpec

def cInsertableBits (firstGeneration : Bool) : Word :=
  if firstGeneration then @MERCED_INSERT@ else @LATER_INSERT@

def cPurgeableBits (firstGeneration : Bool) : Word :=
  if firstGeneration then @MERCED_PURGE@ else @LATER_PURGE@

def cVmPageSize (file : RegisterFile) (firstGeneration : Bool) : RegisterFile :=
  cQueryResult file (cInsertableBits firstGeneration) (cPurgeableBits firstGeneration) 0

private theorem insertableBits_match (firstGeneration : Bool) :
    cInsertableBits firstGeneration = pageMask (advertisedInsertable firstGeneration) := by
  cases firstGeneration <;> decide

private theorem purgeableBits_match (firstGeneration : Bool) :
    cPurgeableBits firstGeneration = pageMask (advertisedPurgeable firstGeneration) := by
  cases firstGeneration <;> decide

private theorem vmPageSize_matches (file : RegisterFile) (firstGeneration : Bool) :
    cVmPageSize file firstGeneration = vmPageSizeResult file firstGeneration := by
  rw [cVmPageSize, vmPageSizeResult, insertableBits_match, purgeableBits_match, queryResult_matches]

-- ITC/ITR, RR and the VHPT all use this insertable-page predicate.
def cInsertableShift (firstGeneration : Bool) (shift : BitVec 6) : Bool :=
  (((cInsertableBits firstGeneration) >>> shift.zeroExtend 64) &&& 1) != 0

-- PTC/PTR extract the page field and use 2^PS for the advertised range.
-- The generic helper clamps smaller (unadvertised) inputs to 4 KiB.
def cPurgeByteSize (shift : BitVec 6) : Word :=
  (1 : Word) <<< (if shift < 12 then 12 else shift.zeroExtend 64)

theorem advertisedPurgeSize (firstGeneration : Bool) (shift : BitVec 6)
    (advertised : ((cPurgeableBits firstGeneration >>> shift.zeroExtend 64) &&& 1) ≠ 0) :
    cPurgeByteSize shift = (1 : Word) <<< shift.zeroExtend 64 := by
  cases firstGeneration <;> simp only [cPurgeableBits, cPurgeByteSize] at * <;> bv_decide

theorem vmPageSizePortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (firstGeneration : Bool) (selector : s.gr 28 = 34)
    (_mode : staticCallMode 34 s.psr) (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s (cVmPageSize s.gr firstGeneration) =
        queryReturn s (vmPageSizeResult s.gr firstGeneration) ∧
      (∀ shift : BitVec 6, cInsertableShift firstGeneration shift =
        ((((pageMask (advertisedInsertable firstGeneration)) >>> shift.zeroExtend 64) &&& 1) != 0)) ∧
      (∀ shift : BitVec 6,
        ((cPurgeableBits firstGeneration >>> shift.zeroExtend 64) &&& 1) ≠ 0 →
        cPurgeByteSize shift = (1 : Word) <<< shift.zeroExtend 64) := by
  have ⟨entryOK, routed, frame, resumes, exits, trap, result⟩ :=
    normalQueryPortal 34 s entry identity tlb perm _ _ selector (by decide) (by decide)
      psr aligned mapped (vmPageSize_matches s.gr firstGeneration)
  refine ⟨entryOK, routed, frame, resumes, exits, trap, result, ?_, advertisedPurgeSize _⟩
  intro shift
  unfold cInsertableShift
  rw [insertableBits_match]

end FunctionImplementation
