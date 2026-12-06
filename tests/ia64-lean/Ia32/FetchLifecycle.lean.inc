/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

def ia32SplitBeforeFetchSpec (subsequent : Bool) (offset : BitVec 12) : Bool :=
  subsequent && decide (offset ≥ 4081)

theorem ia32SplitBeforeFetch_matches (subsequent : Bool) (offset : BitVec 12) :
    (cIa32SplitBeforeFetch (if subsequent then 1 else 0) offset).getLsbD 0 =
      ia32SplitBeforeFetchSpec subsequent offset := by
  dsimp only [cIa32SplitBeforeFetch, ia32SplitBeforeFetchSpec]
  bv_decide

structure FetchAttempt where
  subsequent : Bool
  samePage : Bool
  validFetch : Bool
  boundsProbe : Bool
  lengthProbe : Bool
  length : BitVec 8

def cFetchAttempt (attempt : FetchAttempt) : BitVec 8 :=
  cIa32AdvanceFetch (if attempt.subsequent then 1 else 0) (if attempt.samePage then 1 else 0)
    (if attempt.validFetch then 1 else 0) (if attempt.boundsProbe then 1 else 0)
    (if attempt.lengthProbe then 1 else 0) attempt.length

-- 0 consumes the load, 1 starts a fresh TB, 2 requests #GP, and 3
-- probes the second page before the #GP request.
def fetchAttemptSpec (attempt : FetchAttempt) : BitVec 8 :=
  if attempt.samePage || !attempt.subsequent then
    if attempt.validFetch && decide (attempt.length ≤ 15) then 0
    else if (attempt.validFetch && attempt.lengthProbe) ||
      (!attempt.validFetch && attempt.boundsProbe) then 3 else 2
  else 1

theorem fetchAttempt_matches (attempt : FetchAttempt) :
    cFetchAttempt attempt = fetchAttemptSpec attempt := by
  cases attempt
  dsimp only [cFetchAttempt, fetchAttemptSpec, cIa32AdvanceFetch]
  bv_decide

def runFetchPlan (advance : FetchAttempt → BitVec 8) : List FetchAttempt → BitVec 8
  | [] => 0
  | first :: rest =>
    let status := advance first
    if status = 0 then runFetchPlan advance rest else status

theorem fetchPlan_matches (attempts : List FetchAttempt) :
    runFetchPlan cFetchAttempt attempts = runFetchPlan fetchAttemptSpec attempts := by
  have step : cFetchAttempt = fetchAttemptSpec := funext fetchAttempt_matches
  rw [step]

end IA64.IA32Logic

namespace IA64.IA32Logic

def leaFetchWidths (prefixes : List (BitVec 8)) (address32 : Bool)
    (modrm sib : BitVec 8) : List Nat :=
  let mode := modrm.extractLsb' 6 2
  let rm := modrm.extractLsb' 0 3
  let usesSib := mode != 3 && address32 && rm == 4
  let base := if usesSib then sib.extractLsb' 0 3 else rm
  let displacement :=
    if mode == 3 then []
    else if mode == 1 then [1]
    else if address32 && (mode == 2 || (mode == 0 && base == 5)) then [4]
    else if !address32 && (mode == 2 || (mode == 0 && rm == 6)) then [2]
    else []
  List.replicate (prefixes.length + 2) 1 ++ (if usesSib then [1] else []) ++ displacement

theorem leaFetchWidths_starts (prefixes : List (BitVec 8)) (address32 : Bool)
    (modrm sib : BitVec 8) :
    (leaFetchWidths prefixes address32 modrm sib).take (prefixes.length + 2) =
      List.replicate (prefixes.length + 2) 1 := by
  unfold leaFetchWidths
  simp only [List.append_assoc]
  simp

end IA64.IA32Logic

namespace IA64.IA32Logic

structure FetchChecks where
  samePage : Bool
  allowed : Bool
  needsBoundsProbe : Bool
  needsLengthProbe : Bool

def buildFetchAttempts (subsequent : Bool) (checks : Nat → Nat → FetchChecks)
    (consumed : Nat) : List Nat → List FetchAttempt
  | [] => []
  | width :: rest =>
    let ended := consumed + width
    let gate := checks consumed width
    ⟨subsequent, gate.samePage, gate.allowed, gate.needsBoundsProbe, gate.needsLengthProbe,
      BitVec.ofNat 8 (min ended 16)⟩ :: buildFetchAttempts subsequent checks ended rest

def fetchWidthSpec (subsequent : Bool) (checks : Nat → Nat → FetchChecks)
    (consumed : Nat) : List Nat → BitVec 8
  | [] => 0
  | width :: rest =>
    let probe := checks consumed width
    let ended := consumed + width
    if subsequent && !probe.samePage then 1
    else if !probe.allowed then (if probe.needsBoundsProbe then 3 else 2)
    else if 15 < ended then (if probe.needsLengthProbe then 3 else 2)
    else fetchWidthSpec subsequent checks ended rest

theorem fetchWidths_matches (subsequent : Bool) (checks : Nat → Nat → FetchChecks)
    (consumed : Nat) (widths : List Nat) :
    runFetchPlan cFetchAttempt (buildFetchAttempts subsequent checks consumed widths) =
      fetchWidthSpec subsequent checks consumed widths := by
  rw [fetchPlan_matches]
  induction widths generalizing consumed with
  | nil => rfl
  | cons width widths ih =>
    simp only [buildFetchAttempts, runFetchPlan, fetchAttemptSpec, fetchWidthSpec]
    rw [ih]
    generalize checks consumed width = gate
    rcases gate with ⟨page, allowed, boundsProbe, lengthProbe⟩
    have minFits : min (consumed + width) 16 < 256 := by omega
    have count : min (consumed + width) 16 ≤ 15 ↔ consumed + width ≤ 15 := by omega
    cases subsequent <;> cases page <;> cases allowed <;>
      cases boundsProbe <;> cases lengthProbe <;>
      simp [BitVec.le_def, Nat.mod_eq_of_lt minFits, count, ← Nat.not_le]
    all_goals split <;> simp_all

end IA64.IA32Logic
