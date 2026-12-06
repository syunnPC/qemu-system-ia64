/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- SDM rev. 2.3 Vol. 2 p. 2:444 admits both transition types. The
-- modeled Merced response follows the earlier rev. 1.1 p. 11-95
-- reserve rule and Intel Specification Update 251141-063 erratum 87.
-- The Merced physical-transition result is not a rev. 2.3 claim.
def prefetchStatus (firstGeneration : Bool) (kind reserved2 reserved3 : Word) : Word :=
  let validKind : Prop := if firstGeneration then kind = 0 else kind = 0 ∨ kind = 1
  if validKind ∧ (reserved2 ||| reserved3) = 0 then 1 else -2

def prefetchVisibilityResult (file : RegisterFile) (firstGeneration : Bool) : RegisterFile :=
  palStatusWords file (prefetchStatus firstGeneration (file 29) (file 30) (file 31))

-- SDM Vol. 2 p. 2:407. Error recording is primed by an empty log.
-- MCA and INIT delivery are independent of the stored error details.
structure McPayload where
  map : Word
  processor : Word
  status : Word
  address : Word
  information : Word
  ip : Word

structure McLog where
  valid : Bool
  content : McPayload
  machineCheckPending : Bool
  initPending : Bool

def emptyMcPayload : McPayload := ⟨0, 0, 0, 0, 0, 0⟩

def mcPendingBits (log : McLog) : Word :=
  ((if log.initPending then 1#1 else 0) ++
    (if log.machineCheckPending then 1#1 else 0)).zeroExtend 64

private def clearLogWords (file : RegisterFile) (pending : Word) (reg : Nat) : Word :=
  if reg = 8 then 0 else if reg = 9 then pending
  else if reg = 10 ∨ reg = 11 then 0 else file reg

def clearLogResult (file : RegisterFile) (log : McLog) : RegisterFile × McLog :=
  if (file 29 ||| file 30 ||| file 31) = 0 then
    (clearLogWords file (mcPendingBits log),
     { log with valid := false, content := emptyMcPayload })
  else (palStatusWords file (-2), log)

end FunctionSpec

namespace FunctionImplementation
open FunctionSpec

inductive PrefetchIR where
  | hint
  | checkedHint

-- TCG drops the non-faulting hardware hint. The faulting form completes
-- the address/debug checks synchronously and produces no pending request.
def queuesPrefetch : PrefetchIR → Bool
  | .hint | .checkedHint => false

theorem noOutstandingPrefetch (trace : List PrefetchIR) :
    trace.any queuesPrefetch = false := by
  induction trace with
  | nil => rfl
  | cons access tail ih => cases access <;> simp [queuesPrefetch, ih]

def cPrefetchStatus (firstGeneration : Bool) (kind reserved2 reserved3 : Word) : Word :=
  if (kind = 0 ∨ (firstGeneration = false ∧ kind = 1)) ∧
     reserved2 = 0 ∧ reserved3 = 0 then 1 else -2

def cPrefetchVisibility (file : RegisterFile) (firstGeneration : Bool) : RegisterFile :=
  cReturnStatus file (cPrefetchStatus firstGeneration (file 29) (file 30) (file 31))

private theorem prefetchVisibility_matches (file : RegisterFile) (firstGeneration : Bool) :
    cPrefetchVisibility file firstGeneration = prefetchVisibilityResult file firstGeneration := by
  rw [cPrefetchVisibility, prefetchVisibilityResult, returnStatus_matches]
  congr 1
  generalize file 29 = a
  generalize file 30 = b
  generalize file 31 = c
  cases firstGeneration <;> dsimp [cPrefetchStatus, prefetchStatus] <;> bv_decide

theorem prefetchVisibilityPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (firstGeneration : Bool) (selector : s.gr 28 = 41)
    (_mode : staticCallMode 41 s.psr) (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s (cPrefetchVisibility s.gr firstGeneration) =
        queryReturn s (prefetchVisibilityResult s.gr firstGeneration) ∧
      (∀ {Cpu : Type} (issued : Cpu → List PrefetchIR) (cpu : Cpu),
        (issued cpu).any queuesPrefetch = false) := by
  have ⟨entryOK, route, frame, resumes, exits, noTrap, result⟩ :=
    normalQueryPortal 41 s entry identity tlb perm _ _ selector (by decide) (by decide)
      psr aligned mapped (prefetchVisibility_matches s.gr firstGeneration)
  exact ⟨entryOK, route, frame, resumes, exits, noTrap, result,
    fun issued cpu => noOutstandingPrefetch (issued cpu)⟩

def cMcPending (log : McLog) : Word :=
  (if log.machineCheckPending then 1 else 0) ||| (if log.initPending then 2 else 0)

def cClearLog (file : RegisterFile) (log : McLog) : RegisterFile × McLog :=
  if cPalArgsZero (file 29) (file 30) (file 31) then
    ((fun reg =>
      if reg = 11 then 0 else if reg = 10 then 0 else if reg = 9 then cMcPending log
      else if reg = 8 then 0 else file reg),
     { log with valid := false, content := ⟨0, 0, 0, 0, 0, 0⟩ })
  else (cReturnStatus file (-2), log)

private theorem mcPending_matches (log : McLog) : cMcPending log = mcPendingBits log := by
  cases log with
  | mk valid content mca init => cases mca <;> cases init <;> simp [cMcPending, mcPendingBits] <;> decide

private theorem clearLog_matches (file : RegisterFile) (log : McLog) :
    cClearLog file log = clearLogResult file log := by
  unfold cClearLog clearLogResult
  rw [palArgs_matches, staticArgumentsZero]
  by_cases valid : (file 29 ||| file 30 ||| file 31) = 0
  · have yes : decide ((file 29 ||| file 30 ||| file 31) = 0) = true := decide_eq_true valid
    rw [yes, if_pos valid]
    simp only [if_true, mcPending_matches, emptyMcPayload]
    congr 1
    funext reg
    by_cases h8 : reg = 8 <;> by_cases h9 : reg = 9 <;>
      by_cases h10 : reg = 10 <;> by_cases h11 : reg = 11 <;> simp_all [clearLogWords]
  · have no : decide ((file 29 ||| file 30 ||| file 31) = 0) = false := decide_eq_false valid
    rw [no, if_neg valid]
    simp [returnStatus_matches]

-- PAL_MC_ERROR_INFO declares no information when the log is invalid.
-- The RAS recorder takes its new-error path while the same flag is clear.
def mayRecordNewLog (log : McLog) : Bool := !log.valid

theorem clearLogPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (log : McLog) (selector : s.gr 28 = 21)
    (_mode : staticCallMode 21 s.psr) (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s (cClearLog s.gr log).1 = queryReturn s (clearLogResult s.gr log).1 ∧
      (cClearLog s.gr log).2 = (clearLogResult s.gr log).2 ∧
      (cClearLog s.gr log).2.machineCheckPending = log.machineCheckPending ∧
      (cClearLog s.gr log).2.initPending = log.initPending ∧
      ((s.gr 29 ||| s.gr 30 ||| s.gr 31) = 0 → mayRecordNewLog (cClearLog s.gr log).2 = true) := by
  have same := clearLog_matches s.gr log
  have ⟨entryOK, route, frame, resumes, exits, noTrap, result⟩ :=
    normalQueryPortal 21 s entry identity tlb perm _ _ selector (by decide) (by decide)
      psr aligned mapped (congrArg Prod.fst same)
  refine ⟨entryOK, route, frame, resumes, exits, noTrap, result, congrArg Prod.snd same,
    ?_, ?_, ?_⟩
  · rw [same]
    unfold clearLogResult
    split <;> rfl
  · rw [same]
    unfold clearLogResult
    split <;> rfl
  · intro valid
    rw [same]
    simp [clearLogResult, valid, mayRecordNewLog]

end FunctionImplementation
