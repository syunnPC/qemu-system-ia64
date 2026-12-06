/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- SDM Vol. 2 §§11.10.2.1–11.10.2.2. The mapped destination and synchronous
-- fetches are premises of the normal continuation.
def staticCallMode (index psr : Word) : Prop :=
  let it := psr.getLsbD 36
  let dt := psr.getLsbD 17
  let rt := psr.getLsbD 27
  ¬it ∧ ¬dt ∧ ¬rt ∨ (it ∧ dt ∧ rt ∧ index ≠ 3 ∧ index ≠ 45 ∧ index ≠ 50)

def staticCallPsr (psr : Word) : Prop :=
  psr.getLsbD 44 = true ∧
    psr &&& 0x00006fe707044002 = 0

theorem physicalModeAdmissible (index : Word) :
    staticCallMode index 0x100000000000 ∧ staticCallPsr 0x100000000000 := by
  unfold staticCallMode staticCallPsr
  exact ⟨Or.inl ⟨by decide, by decide, by decide⟩, by decide⟩

theorem virtualModeAdmissible (index : Word) :
    staticCallMode index 0x101008022000 ↔ index ≠ 3 ∧ index ≠ 45 ∧ index ≠ 50 := by
  unfold staticCallMode
  simp


structure PortalState where
  gr : Nat → Word
  nat : BitVec 128
  b0 : Word
  psr : Word
  ip : Word
  rseFrame : Word

def staticUnsupported (s : PortalState) : PortalState :=
  { s with gr := unsupportedResults s.gr, nat := defaultStatusTags s.nat, ip := s.b0 }

end FunctionSpec

namespace FunctionImplementation

open FunctionSpec

def cMatchesEntry (psr address entry : Word) (identityPa tlbPa : Option Word)
    (tlbPerm : Byte) : Bool :=
  if !psr.getLsbD @PSR_IT_BIT@ then address == entry
  else match identityPa with
    | some pa => pa == entry
    | none => match tlbPa with
      | some pa => (tlbPerm &&& @TLB_X@ != 0) && pa == entry
      | none => false

def cPortalResumes (flags : BitVec 32) : Bool := (flags &&& @RESUMED@) != 0
def cPortalExits (flags : BitVec 32) : Bool := (flags &&& @EXIT_FLAGS@) != 0

-- The state at the normal br.many b0 continuation. Fetch faults and events
-- before this completion are outside this transition.
def cStaticPortal (s : PortalState) : PortalState :=
  { s with gr := cPalUnsupported s.gr, nat := cPalClearsTags s.nat,
           psr := s.psr &&& ~~~@PSR_RI_MASK@, ip := c_ia64_ip_bundle_addr s.b0 }

theorem portalZeroFlags : cPortalResumes 0 = false ∧ cPortalExits 0 = false := by decide

theorem physicalEntry (psr address entry : Word) (identity tlb : Option Word) (perm : Byte)
    (translationOff : psr.getLsbD 36 = false) :
    cMatchesEntry psr address entry identity tlb perm = (address == entry) := by
  simp only [cMatchesEntry, translationOff]
  rfl

theorem virtualEntry (psr address entry : Word)
    (translationOn : psr.getLsbD 36 = true) :
    cMatchesEntry psr address entry none (some entry) 4 = true := by
  simp only [cMatchesEntry, translationOn]
  simp

theorem staticPortal_matches (index : Word) (s : PortalState)
    (optional : index ∈ staticDefaultIndices)
    (psr : staticCallPsr s.psr) (alignedReturn : s.b0 &&& 15 = 0) :
    cPalRoutesDefault index = true ∧ cPalPopsFrame index = false ∧
      cStaticPortal s = staticUnsupported s := by
  refine ⟨(staticDefaultRoute index optional).1, (staticDefaultRoute index optional).2, ?_⟩
  obtain ⟨gr, tags, b0, flags, ip, frame⟩ := s
  unfold cStaticPortal staticUnsupported
  have ri : flags &&& ~~~@PSR_RI_MASK@ = flags := by
    obtain ⟨_, clear⟩ := psr
    bv_decide
  have target : c_ia64_ip_bundle_addr b0 = b0 := by
    unfold c_ia64_ip_bundle_addr
    bv_decide
  rw [show cPalUnsupported gr = unsupportedResults gr from funext (palUnsupported_matches gr)]
  rw [palTags_matches, ri, target]

-- The legal virtual case requires the selected instruction translation to
-- resolve to the trampoline with execute permission, possibly via the
-- firmware identity fast path. The legal physical case uses its exact PA.
def mapsPortal (state : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) : Prop :=
  if state.psr.getLsbD 36 then
    identity = some entry ∨ (identity = none ∧ tlb = some entry ∧ perm &&& 4 ≠ 0)
  else state.ip = entry

theorem mappedPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true := by
  unfold mapsPortal at mapped
  cases h : s.psr.getLsbD 36
  · simp only [h, Bool.false_eq_true, if_false] at mapped
    simp only [cMatchesEntry, h, Bool.not_false, if_true, mapped]
    simp
  · simp only [h, if_true] at mapped
    rcases mapped with hId | ⟨hId, hTlb, executable⟩
    · simp only [cMatchesEntry, h, Bool.not_true, Bool.false_eq_true, if_false, hId]
      simp
    · simp only [cMatchesEntry, h, Bool.not_true, Bool.false_eq_true, if_false, hId, hTlb]
      have b : ((perm &&& 4) != 0) = true := by
        exact bne_iff_ne.mpr executable
      simp only [b, Bool.true_and]
      simp

-- The branch dispatcher supplies TAKEN as the sole condition and zero ISR.
-- A valid implemented return address excludes the remaining address trap.
def cNormalReturnNoTrap (trapPsr : Word) (targetImplemented : Bool) : Bool :=
  targetImplemented && decide (trapPsr &&& @PSR_TB@ = 0) &&
    decide (trapPsr &&& @PSR_SS@ = 0)

theorem normalReturnNoTrap (psr : Word) (status : staticCallPsr psr) :
    cNormalReturnNoTrap psr true = true := by
  obtain ⟨_, clear⟩ := status
  unfold cNormalReturnNoTrap
  bv_decide

theorem staticPortalContinuation (s : PortalState) (entry : Word)
    (identity tlb : Option Word) (perm : Byte)
    (optional : s.gr 28 ∈ staticDefaultIndices) (_mode : staticCallMode (s.gr 28) s.psr)
    (psr : staticCallPsr s.psr) (alignedReturn : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = true ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧ cStaticPortal s = staticUnsupported s := by
  have ⟨route, frame, returned⟩ := staticPortal_matches (s.gr 28) s optional psr alignedReturn
  exact ⟨mappedPortal s entry identity tlb perm mapped, route, frame,
         portalZeroFlags.1, portalZeroFlags.2, normalReturnNoTrap s.psr psr, returned⟩

@PROCEDURE_THEOREMS@

end FunctionImplementation

namespace FunctionSpec

def returnedStatus (s : PortalState) (status : Word) : PortalState :=
  { s with gr := palStatusWords s.gr status, nat := defaultStatusTags s.nat, ip := s.b0 }

end FunctionSpec

namespace FunctionImplementation

open FunctionSpec

def cStaticService (s : PortalState) (regs : RegisterFile) : PortalState :=
  { s with gr := regs, nat := cPalClearsTags s.nat,
           psr := s.psr &&& ~~~@PSR_RI_MASK@, ip := c_ia64_ip_bundle_addr s.b0 }

private theorem staticService_matches (s : PortalState) (regs : RegisterFile) (status : Word)
    (result : regs = palStatusWords s.gr status)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0) :
    cStaticService s regs = returnedStatus s status := by
  obtain ⟨gr, tags, b0, flags, ip, frame⟩ := s
  unfold cStaticService returnedStatus
  have ri : flags &&& ~~~@PSR_RI_MASK@ = flags := by
    obtain ⟨_, clear⟩ := psr
    bv_decide
  have target : c_ia64_ip_bundle_addr b0 = b0 := by
    unfold c_ia64_ip_bundle_addr
    bv_decide
  rw [result, palTags_matches, ri, target]

-- The TCG machine has no asynchronous processor-cache transactions
-- that may produce a deferred machine check after the helper returns.
theorem mcDrainPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (selector : s.gr 28 = 22) (_mode : staticCallMode 22 s.psr)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm)
    (pending : Nat) (completed : pending = 0) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧ pending = 0 ∧
      cStaticService s (cPalMcDrain s.gr) =
        returnedStatus s (drainStatus (s.gr 29) (s.gr 30) (s.gr 31)) := by
  refine ⟨mappedPortal s entry identity tlb perm mapped, ?_, ?_, portalZeroFlags.1,
    portalZeroFlags.2, normalReturnNoTrap s.psr psr, completed, ?_⟩
  · rw [selector]
    decide
  · rw [selector]
    decide
  · exact staticService_matches s _ _ (palMcDrain_matches s.gr) psr aligned

-- There are no persistent modeled CPU cache data or tag arrays to
-- initialize. This request neither writes memory nor affects other levels.
theorem cacheInitPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (selector : s.gr 28 = 3) (_mode : staticCallMode 3 s.psr)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm)
    (cacheLines : Nat) (absent : cacheLines = 0) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧ cacheLines = 0 ∧
      cStaticService s (cPalCacheInit s.gr) =
        returnedStatus s (cacheInitStatus (s.gr 29) (s.gr 30) (s.gr 31)) := by
  refine ⟨mappedPortal s entry identity tlb perm mapped, ?_, ?_, portalZeroFlags.1,
    portalZeroFlags.2, normalReturnNoTrap s.psr psr, absent, ?_⟩
  · rw [selector]
    decide
  · rw [selector]
    decide
  · exact staticService_matches s _ _ (palCacheInit_matches s.gr) psr aligned

end FunctionImplementation
