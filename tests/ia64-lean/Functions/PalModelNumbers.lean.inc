/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- SDM Vol. 2 PAL_PTCE_INFO (p. 2:453) and Vol. 3 ptc.e (p. 3:230).
def ptceInfoResult (regs : RegisterFile) : RegisterFile :=
  queryResult regs 0 (1#32 ++ 1#32) 0

-- Addresses visited by the architected nested purge loop.
def ptceAddresses (base counts strides : Word) : List Word :=
  let outer := (counts.extractLsb' 32 32).toNat
  let inner := (counts.extractLsb' 0 32).toNat
  let outerStride := (strides.extractLsb' 32 32).zeroExtend 64
  let innerStride := (strides.extractLsb' 0 32).zeroExtend 64
  (List.range outer).flatMap fun i =>
    (List.range inner).map fun j =>
      base + BitVec.ofNat 64 i * (outerStride + BitVec.ofNat 64 inner * innerStride) +
        BitVec.ofNat 64 j * innerStride

-- Cache occupancy at the helper and serialization boundaries. A row is
-- interpreted by its original entry identity, even if an invalid tail is trimmed.
structure PtceEntry where
  valid : Bool
  translationRegister : Bool
  pending : Bool
  deriving DecidableEq

def ptceResultEntry (entry : PtceEntry) : PtceEntry :=
  -- PTCE purges all TC entries. The subsequent serialization also
  -- completes any previously requested purge, including PTR on a TR.
  if entry.valid && (!entry.translationRegister || entry.pending)
  then { entry with valid := false, pending := false } else entry

-- SDM Vol. 2 PAL_FIXED_ADDR (p. 2:391) and CR64 id/eid width.
def fixedAddressResult (regs : RegisterFile) (index : Word) : RegisterFile :=
  queryResult regs index 0 0

-- SDM Vol. 2 PAL_RSE_INFO (p. 2:455), Fig. 11-43 and Table 11-115.
def rseInfoResult (regs : RegisterFile) : RegisterFile := queryResult regs (128 - 32) 0 0

-- SDM Vol. 2 PAL_VERSION (p. 2:465), Fig. 11-46.
def palBcd (x : BitVec 16) : Bool :=
  ([0, 4, 8, 12] : List Nat).all fun bit => x.extractLsb' bit 4 < 10

def palDeclaredVersion (raw : Word) : Bool :=
  raw.extractLsb' 48 16 == 0 && raw.extractLsb' 16 8 == 0 &&
    palBcd (raw.extractLsb' 32 16) && palBcd (raw.extractLsb' 0 16)

def versionResult (regs : RegisterFile) (release : Word) : RegisterFile :=
  let declared := (0#16 ++ release.extractLsb' 32 16 ++ release.extractLsb' 24 8 ++
    0#8 ++ release.extractLsb' 0 16)
  queryResult regs declared declared 0

end FunctionSpec

namespace FunctionImplementation
open FunctionSpec

def cPtceInfo (regs : RegisterFile) : RegisterFile :=
  cQueryResult regs 0 ((1 : Word) <<< 32 ||| 1) 0

private theorem ptceInfo_matches (regs : RegisterFile) : cPtceInfo regs = ptceInfoResult regs :=
  queryResult_matches _ _ _ _

def cPtceMarkEntry (entry : PtceEntry) : PtceEntry :=
  if !entry.translationRegister && entry.valid then { entry with pending := true } else entry

def cPtceCompleteEntry (entry : PtceEntry) : PtceEntry :=
  if entry.valid && entry.pending then { entry with valid := false, pending := false } else entry

theorem ptceDoesNotMarkTR (entry : PtceEntry) (isTR : entry.translationRegister = true) :
    cPtceMarkEntry entry = entry := by
  simp [cPtceMarkEntry, isTR]

-- Legal, completed ptc.e iterations followed by instruction/data serialization.
-- This is the purge loop's cache effect, not a claim about an interrupted loop.
def cPtceLoop (regs : RegisterFile) (cache : List PtceEntry) : List PtceEntry :=
  let result := cPtceInfo regs
  let calls := ptceAddresses (result 9) (result 10) (result 11)
  let marked := calls.foldl (fun entries _ => entries.map cPtceMarkEntry) cache
  marked.map cPtceCompleteEntry

theorem ptceInfoLoop (regs : RegisterFile) (cache : List PtceEntry)
    (validArgs : cPalArgsZero (regs 29) (regs 30) (regs 31) = true) :
    (cPtceInfo regs) 8 = 0 ∧
      ptceAddresses ((cPtceInfo regs) 9) ((cPtceInfo regs) 10) ((cPtceInfo regs) 11) = [0] ∧
      cPtceLoop regs cache = cache.map ptceResultEntry := by
  have success : (cPtceInfo regs) 8 = 0 := by simp [cPtceInfo, cQueryResult, validArgs]
  have operands :
      ptceAddresses ((cPtceInfo regs) 9) ((cPtceInfo regs) 10) ((cPtceInfo regs) 11) = [0] := by
    simp only [cPtceInfo, cQueryResult, validArgs, if_true]
    decide
  refine ⟨success, operands, ?_⟩
  simp only [cPtceLoop]
  rw [operands]
  simp only [List.foldl_cons, List.foldl_nil, List.map_map]
  apply List.map_congr_left
  intro entry _
  cases entry with
  | mk v tr p =>
    cases v <;> cases tr <;> cases p <;>
      simp_all [cPtceMarkEntry, cPtceCompleteEntry, ptceResultEntry]

def cFixedAddress (regs : RegisterFile) (index : Word) : RegisterFile :=
  cQueryResult regs (index &&& 0xffff) 0 0

def cRseInfo (regs : RegisterFile) : RegisterFile := cQueryResult regs 96 0 0

def cVersion (regs : RegisterFile) (release : Word) : RegisterFile :=
  cQueryResult regs release release 0

def palDeclaredVersions : List Word := @PAL_VERSIONS@

private theorem versionReserved (release : Word) (model : release ∈ palDeclaredVersions) :
    release = (0#16 ++ release.extractLsb' 32 16 ++ release.extractLsb' 24 8 ++
    0#8 ++ release.extractLsb' 0 16) := by
  have wellFormed : palDeclaredVersions.all palDeclaredVersion = true := by decide
  have bits := List.all_eq_true.mp wellFormed _ model
  simp only [palDeclaredVersion, Bool.and_eq_true, beq_iff_eq] at bits
  bv_decide

private theorem fixedAddress_matches (regs : RegisterFile) (index : Word)
    (bounded : index < 65536) : cFixedAddress regs index = fixedAddressResult regs index := by
  have mask : index &&& 0xffff = index := by bv_decide
  rw [cFixedAddress, fixedAddressResult, mask, queryResult_matches]

-- cpu_get_free_index starts at zero and returns one greater than the
-- largest already assigned index. During initial board creation each
-- realization appends a new CPU to the existing list.
def nextBootCpuIndex (assigned : List Nat) : Nat :=
  assigned.foldl (fun next i => max next (i + 1)) 0

theorem nextBootCpuIndex_contiguous (count : Nat) :
    nextBootCpuIndex (List.range count) = count := by
  induction count with
  | zero => rfl
  | succ n ih =>
    unfold nextBootCpuIndex at *
    rw [List.range_succ, List.foldl_append, ih]
    simp

theorem bootCpuIndex_fits (count : Nat) (supported : count ≤ 64) :
    BitVec.ofNat 64 (nextBootCpuIndex (List.range count)) < 65536 := by
  rw [nextBootCpuIndex_contiguous]
  have small : count < 2 ^ 64 := by omega
  change count % 2 ^ 64 < 65536
  rw [Nat.mod_eq_of_lt small]
  omega

-- Distinct allocated indices in the 16-bit interconnect domain cannot
-- collide under the helper's mask.
theorem fixedAddressIndex_unique (a b : Word) (boundA : a < 65536) (boundB : b < 65536) :
    (a &&& 0xffff = b &&& 0xffff) ↔ a = b := by
  bv_decide

private theorem rseInfo_matches (regs : RegisterFile) : cRseInfo regs = rseInfoResult regs :=
  queryResult_matches _ _ _ _

private theorem version_matches (regs : RegisterFile) (release : Word)
    (model : release ∈ palDeclaredVersions) : cVersion regs release = versionResult regs release := by
  unfold cVersion versionResult
  rw [queryResult_matches, ← versionReserved release model]

-- Parameterize the static portal over the service-specific numeric result.
private theorem normalQueryPortal (index : Word) (s : PortalState) (entry : Word)
    (identity tlb : Option Word) (perm : Byte) (regs reference : RegisterFile)
    (selector : s.gr 28 = index) (routed : cPalRoutesDefault index = false)
    (static : cPalPopsFrame index = false) (psr : staticCallPsr s.psr)
    (aligned : s.b0 &&& 15 = 0) (mapped : mapsPortal s entry identity tlb perm)
    (result : regs = reference) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s regs = queryReturn s reference := by
  rw [selector, result]
  exact ⟨mappedPortal s entry identity tlb perm mapped, routed, static, portalZeroFlags.1,
    portalZeroFlags.2, normalReturnNoTrap s.psr psr, queryService_matches _ _ psr aligned⟩

@PROCEDURES@

theorem ptceInfoQueryAndLoop (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (cache : List PtceEntry) (selector : s.gr 28 = 6)
    (mode : staticCallMode 6 s.psr) (psr : staticCallPsr s.psr)
    (aligned : s.b0 &&& 15 = 0) (mapped : mapsPortal s entry identity tlb perm) :
    (cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s (cPtceInfo s.gr) = queryReturn s (ptceInfoResult s.gr)) ∧
    (cPalArgsZero (s.gr 29) (s.gr 30) (s.gr 31) = true →
      (cPtceInfo s.gr) 8 = 0 ∧
      ptceAddresses ((cPtceInfo s.gr) 9) ((cPtceInfo s.gr) 10) ((cPtceInfo s.gr) 11) = [0] ∧
      cPtceLoop s.gr cache = cache.map ptceResultEntry) :=
  ⟨ptceInfoPortal s entry identity tlb perm selector mode psr aligned mapped,
    ptceInfoLoop s.gr cache⟩

end FunctionImplementation
