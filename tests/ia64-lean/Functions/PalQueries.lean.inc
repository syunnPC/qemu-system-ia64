/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- SDM Vol. 2 §§11.10.2.2, PAL_CACHE_SUMMARY (p. 2:384) and
-- PAL_DEBUG_INFO (p. 2:390). A nonzero reserved argument may be
-- diagnosed as invalid argument. QEMU always chooses that diagnosis.
def queryResult (regs : RegisterFile) (first second third : Word) (reg : Nat) : Word :=
  if (regs 29 ||| regs 30 ||| regs 31) ≠ 0 then palStatusWords regs (-2) reg
  else if reg = 8 then 0
  else if reg = 9 then first
  else if reg = 10 then second
  else if reg = 11 then third
  else regs reg

def cacheHierarchy (splitL2 : Bool) : List Nat := [2, if splitL2 then 2 else 1, 1]

def cacheSummaryResult (regs : RegisterFile) (splitL2 : Bool) : RegisterFile :=
  let levels := cacheHierarchy splitL2
  queryResult regs (.ofNat 64 levels.length) (.ofNat 64 levels.sum) 0

def debugInfoResult (regs : RegisterFile) : RegisterFile :=
  -- Eight implemented registers of each kind, with consecutive even/odd pairs.
  queryResult regs 4 4 0

def queryReturn (s : PortalState) (regs : RegisterFile) : PortalState :=
  { s with gr := regs, nat := defaultStatusTags s.nat, ip := s.b0 }

end FunctionSpec

namespace FunctionImplementation
open FunctionSpec

def cQueryResult (regs : RegisterFile) (first second third : Word) (reg : Nat) : Word :=
  if cPalArgsZero (regs 29) (regs 30) (regs 31) then
    if reg = 11 then third else if reg = 10 then second else if reg = 9 then first
    else if reg = 8 then 0 else regs reg
  else cReturnStatus regs (-2) reg

-- The validity domain of pal_cache_info_for_model. Each accepted probe is
-- one cache; unified L2/L3 accept only the data/unified probe.
def cCacheExists (merced splitL2 : Bool) (level kind : Nat) : Bool :=
  decide (0 < kind ∧ kind ≤ 2 ∧ level < 3) &&
    (if level = 0 then true else if level = 1 then (!merced && splitL2) || kind == 2
     else kind == 2)

private theorem cacheHierarchy_matches (merced splitL2 : Bool)
    (consistent : merced = true → splitL2 = false) :
    (List.range 3).map (fun level =>
      ([1, 2] : List Nat).countP (cCacheExists merced splitL2 level)) =
      cacheHierarchy splitL2 := by
  cases merced <;> cases splitL2 <;> first | rfl | contradiction | simp_all

def cCacheSummary (regs : RegisterFile) (splitL2 : Bool) : RegisterFile :=
  cQueryResult regs 3 (if splitL2 then 5 else 4) 0

def cDebugInfo (regs : RegisterFile) : RegisterFile :=
  cQueryResult regs @INSTRUCTION_PAIRS@ @DATA_PAIRS@ 0

private theorem queryResult_matches (regs : RegisterFile) (first second third : Word) :
    cQueryResult regs first second third = queryResult regs first second third := by
  funext reg
  unfold cQueryResult queryResult
  rw [palArgs_matches, staticArgumentsZero]
  by_cases valid : (regs 29 ||| regs 30 ||| regs 31) = 0
  · have notInvalid : ¬ ((regs 29 ||| regs 30 ||| regs 31) ≠ 0) :=
      fun invalid => invalid valid
    rw [if_neg notInvalid]
    have yes : (decide ((regs 29 ||| regs 30 ||| regs 31) = 0)) = true :=
      decide_eq_true valid
    rw [yes]
    simp only [if_true]
    by_cases h8 : reg = 8 <;> by_cases h9 : reg = 9 <;>
      by_cases h10 : reg = 10 <;> by_cases h11 : reg = 11 <;>
      simp_all
  · rw [if_pos valid]
    have no : (decide ((regs 29 ||| regs 30 ||| regs 31) = 0)) = false :=
      decide_eq_false valid
    rw [no]
    exact congrFun (returnStatus_matches regs (-2)) reg

private theorem cacheSummary_matches (regs : RegisterFile) (splitL2 : Bool) :
    cCacheSummary regs splitL2 = cacheSummaryResult regs splitL2 := by
  cases splitL2 <;> exact queryResult_matches _ _ _ _

private theorem debugInfo_matches (regs : RegisterFile) :
    cDebugInfo regs = debugInfoResult regs :=
  queryResult_matches _ _ _ _

private theorem queryService_matches (s : PortalState) (regs : RegisterFile)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0) :
    cStaticService s regs = queryReturn s regs := by
  obtain ⟨gr, tags, b0, flags, ip, frame⟩ := s
  unfold cStaticService queryReturn
  have ri : flags &&& ~~~@PSR_RI_MASK@ = flags := by
    obtain ⟨_, clear⟩ := psr
    bv_decide
  have target : c_ia64_ip_bundle_addr b0 = b0 := by
    unfold c_ia64_ip_bundle_addr
    bv_decide
  rw [palTags_matches, ri, target]

theorem cacheSummaryPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (merced splitL2 : Bool) (selector : s.gr 28 = 4) (_mode : staticCallMode 4 s.psr)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm)
    (consistent : merced = true → splitL2 = false) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      (List.range 3).map (fun level =>
        ([1, 2] : List Nat).countP (cCacheExists merced splitL2 level)) = cacheHierarchy splitL2 ∧
      cStaticService s (cCacheSummary s.gr splitL2) =
        queryReturn s (cacheSummaryResult s.gr splitL2) := by
  refine ⟨mappedPortal s entry identity tlb perm mapped, ?_, ?_, portalZeroFlags.1,
    portalZeroFlags.2, normalReturnNoTrap s.psr psr, cacheHierarchy_matches _ _ consistent, ?_⟩
  · rw [selector]
    decide
  · rw [selector]
    decide
  · rw [cacheSummary_matches]
    exact queryService_matches _ _ psr aligned

theorem debugInfoPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (selector : s.gr 28 = 11) (_mode : staticCallMode 11 s.psr)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s (cDebugInfo s.gr) = queryReturn s (debugInfoResult s.gr) := by
  refine ⟨mappedPortal s entry identity tlb perm mapped, ?_, ?_, portalZeroFlags.1,
    portalZeroFlags.2, normalReturnNoTrap s.psr psr, ?_⟩
  · rw [selector]
    decide
  · rw [selector]
    decide
  · rw [debugInfo_matches]
    exact queryService_matches _ _ psr aligned

end FunctionImplementation

namespace FunctionSpec

-- SDM Vol. 2, PAL_FREQ_RATIOS, p. 2:393 and Fig. 11-12.
structure PalRateRatio where
  numerator : BitVec 32
  denominator : BitVec 32

structure PalClockProfile where
  referenceHz : Nat
  itcHz : Nat
  processor : PalRateRatio
  bus : PalRateRatio
  itc : PalRateRatio

def ratioWord (r : PalRateRatio) : Word := r.numerator ++ r.denominator

def ratiosResult (regs : RegisterFile) (p : PalClockProfile) : RegisterFile :=
  queryResult regs (ratioWord p.processor) (ratioWord p.bus) (ratioWord p.itc)

def validClockProfile (p : PalClockProfile) : Prop :=
  p.referenceHz > 0 ∧ p.processor.denominator ≠ 0 ∧ p.bus.denominator ≠ 0 ∧
  p.itc.denominator ≠ 0 ∧
  p.referenceHz * p.itc.numerator.toNat = p.itcHz * p.itc.denominator.toNat

end FunctionSpec

namespace FunctionImplementation
open FunctionSpec

def palClockProfiles : List (String × PalClockProfile) :=
  @CLOCK_PROFILES@

private theorem clockProfiles_valid (name : String) (p : PalClockProfile)
    (registered : (name, p) ∈ palClockProfiles) : validClockProfile p := by
  let check : String × PalClockProfile → Bool := fun (_, p) =>
    (p.referenceHz > 0) && p.processor.denominator != 0 && p.bus.denominator != 0 &&
    p.itc.denominator != 0 &&
    p.referenceHz * p.itc.numerator.toNat == p.itcHz * p.itc.denominator.toNat
  have all : palClockProfiles.all check = true := by decide
  have valid := List.all_eq_true.mp all _ registered
  simpa [check, validClockProfile, and_assoc] using valid

-- IA64_FREQUENCY_RATIO uses uint64_t shift and OR.
def cRatioWord (r : PalRateRatio) : Word :=
  (r.numerator.zeroExtend 64 <<< (32 : Nat)) ||| r.denominator.zeroExtend 64

private theorem ratioWord_matches (r : PalRateRatio) : cRatioWord r = ratioWord r := by
  obtain ⟨n, d⟩ := r
  unfold cRatioWord ratioWord
  bv_decide

def cFreqRatios (regs : RegisterFile) (p : PalClockProfile) : RegisterFile :=
  cQueryResult regs (cRatioWord p.processor) (cRatioWord p.bus) (cRatioWord p.itc)

theorem freqRatiosPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (name : String) (p : PalClockProfile)
    (registered : (name, p) ∈ palClockProfiles)
    (selector : s.gr 28 = 14) (_mode : staticCallMode 14 s.psr)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧ validClockProfile p ∧
      cStaticService s (cFreqRatios s.gr p) = queryReturn s (ratiosResult s.gr p) := by
  refine ⟨mappedPortal s entry identity tlb perm mapped, ?_, ?_, portalZeroFlags.1,
    portalZeroFlags.2, normalReturnNoTrap s.psr psr, clockProfiles_valid _ _ registered, ?_⟩
  · rw [selector]
    decide
  · rw [selector]
    decide
  · simp only [cFreqRatios, ratiosResult, ratioWord_matches, queryResult_matches]
    exact queryService_matches _ _ psr aligned

end FunctionImplementation

namespace FunctionSpec

-- Intel Itanium 800/733 MHz Datasheet 249634-002, Tables 2-14 and 2-22.
-- The BCLK period is in ps. The 800 MHz label supplies the nominal core rate.
def mercedNominalCoreHz : Nat := 800000000

def mercedBusCoreCompatible (busNumerator coreDenominator : Nat) : Prop :=
  ((busNumerator, coreDenominator) = (2, 11) ∨
    (busNumerator, coreDenominator) = (2, 12)) ∧
  7500 * mercedNominalCoreHz * busNumerator ≤ 1000000000000 * coreDenominator ∧
    1000000000000 * coreDenominator ≤ 7650 * mercedNominalCoreHz * busNumerator

theorem merced800DatasheetChoice :
    mercedBusCoreCompatible 2 12 ∧ ¬ mercedBusCoreCompatible 2 11 := by
  unfold mercedBusCoreCompatible
  decide

def palRatioNumerator (word : Word) : Nat := (word >>> (32 : Nat)).toNat

def palRatioDenominator (word : Word) : Nat := (word.truncate 32).toNat

end FunctionSpec

namespace FunctionImplementation
open FunctionSpec

def cMerced800ClockProfile : PalClockProfile := @MERCED_800_CLOCK_PROFILE@

theorem merced800FreqRatiosPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (selector : s.gr 28 = 14) (mode : staticCallMode 14 s.psr)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) (args : (s.gr 29 ||| s.gr 30 ||| s.gr 31) = 0) :
    let out := cStaticService s (cFreqRatios s.gr cMerced800ClockProfile)
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
    out.gr 8 = 0 ∧ out.gr 9 = 0x800000001 ∧ out.gr 10 = 0x400000003 ∧
    out.gr 11 = 0x800000001 ∧ out.ip = s.b0 ∧
    cMerced800ClockProfile.referenceHz = 100000000 ∧
    cMerced800ClockProfile.referenceHz * palRatioNumerator (out.gr 9) =
      mercedNominalCoreHz * palRatioDenominator (out.gr 9) ∧
    mercedBusCoreCompatible 2 12 ∧ ¬ mercedBusCoreCompatible 2 11 ∧
    palRatioNumerator (out.gr 10) * palRatioDenominator (out.gr 9) * 12 =
      palRatioNumerator (out.gr 9) * palRatioDenominator (out.gr 10) * 2 := by
  have model : ("merced-800", cMerced800ClockProfile) ∈ palClockProfiles := by
    simp [palClockProfiles, cMerced800ClockProfile]
  obtain ⟨entryMatch, _, _, _, _, _, _, ret⟩ :=
    freqRatiosPortal s entry identity tlb perm "merced-800" cMerced800ClockProfile
      model selector mode psr aligned mapped
  dsimp only
  rw [ret]
  refine ⟨entryMatch, ?_⟩
  simp [queryReturn, ratiosResult, queryResult, args, cMerced800ClockProfile,
    merced800DatasheetChoice.1, merced800DatasheetChoice.2] <;> decide

theorem merced800FreqRatiosWitness :
    ∃ s : PortalState,
      s.gr 28 = 14 ∧ staticCallMode 14 s.psr ∧ staticCallPsr s.psr ∧
      s.b0 &&& 15 = 0 ∧ mapsPortal s 0x1000 none none 0 ∧ (s.gr 29 ||| s.gr 30 ||| s.gr 31) = 0 ∧
      (cStaticService s (cFreqRatios s.gr cMerced800ClockProfile)).gr 10 = 0x400000003 := by
  let s : PortalState :=
    ⟨fun reg => if reg = 28 then 14 else 0, 0, 0x2000, 0x100000000000, 0x1000, 0⟩
  have legal := physicalModeAdmissible 14
  have mapped : mapsPortal s 0x1000 none none 0 := by
    unfold mapsPortal
    decide
  refine ⟨s, by decide, legal.1, legal.2, by decide, mapped, by decide, ?_⟩
  have result := merced800FreqRatiosPortal s 0x1000 none none 0
    (by decide) legal.1 legal.2 (by decide) mapped (by decide)
  exact result.2.2.2.1

end FunctionImplementation
