/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

structure LeaInputs where
  location : FlagContext
  tb : LeaTBContext
  prefixes : List (BitVec 8)
  modrm : BitVec 8
  sib : BitVec 8
  displacement : BitVec 32
  previousPosition : BitVec 32
  flags : BitVec 32
  psr : BitVec 64
  breakpoints : BitVec 32
  gprs : BitVec 3 → BitVec 64

inductive LeaOutcome where
  | nativeDispatch
  | replayNextBlock
  | generalProtection
  | probeCodePage
  | checkedFetch
  | intercept (iim : BitVec 64) (code : BitVec 32)
  | disabledHighBank
  | retired (result : Option LeaRetirement)

def cLeaInstruction (input : LeaInputs) (subsequent : Bool) (pageOffset : BitVec 12)
    (attempts : List FetchAttempt) : LeaOutcome :=
  let loc := input.location
  if !loc.ia32 then .nativeDispatch
  else if (cIa32SplitBeforeFetch (if subsequent then 1 else 0) pageOffset).getLsbD 0 then .replayNextBlock
  else
    let plan := runFetchPlan cFetchAttempt attempts
    if plan = 1 then .replayNextBlock
    else if plan = 2 then .generalProtection
    else if plan = 3 then .probeCodePage
    else if !loc.fetchAdmitted then .checkedFetch
    else match cLeaRawFault loc.code32 input.prefixes input.modrm input.sib input.displacement with
      | some (iim, code) => .intercept iim code
      | none =>
        if loc.psrDfh then .disabledHighBank
        else .retired (cLeaRetire loc input.tb input.prefixes input.modrm input.sib input.displacement
          input.flags input.psr input.breakpoints input.gprs)

def leaInstructionSpecWithPlan (input : LeaInputs) (subsequent : Bool) (pageOffset : BitVec 12)
    (plan : BitVec 8) : LeaOutcome :=
  let loc := input.location
  if !loc.ia32 then .nativeDispatch
  else if ia32SplitBeforeFetchSpec subsequent pageOffset then .replayNextBlock
  else
    if plan = 1 then .replayNextBlock
    else if plan = 2 then .generalProtection
    else if plan = 3 then .probeCodePage
    else if !loc.fetchAdmitted then .checkedFetch
    else match leaRawFaultSpec loc.code32 input.prefixes input.modrm input.sib input.displacement with
      | some (iim, code) => .intercept iim code
      | none =>
        if loc.psrDfh then .disabledHighBank
        else .retired (leaRetireSpec loc input.tb input.prefixes input.modrm input.sib input.displacement
          input.flags input.previousPosition input.psr input.breakpoints input.gprs)

def leaInstructionSpec (input : LeaInputs) (subsequent : Bool) (pageOffset : BitVec 12)
    (attempts : List FetchAttempt) : LeaOutcome :=
  leaInstructionSpecWithPlan input subsequent pageOffset (runFetchPlan fetchAttemptSpec attempts)

theorem leaInstruction_matches (input : LeaInputs) (subsequent : Bool) (pageOffset : BitVec 12)
    (attempts : List FetchAttempt)
    (legal : leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes)
    (saved : input.location.savedPc ≠ -1)
    (address : input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32)
    (relative : input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32)
    (validDirect : input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) :
    cLeaInstruction input subsequent pageOffset attempts =
      leaInstructionSpec input subsequent pageOffset attempts := by
  simp only [cLeaInstruction, leaInstructionSpec, leaInstructionSpecWithPlan, ia32SplitBeforeFetch_matches,
    fetchPlan_matches, leaRawFault_matches]
  cases fault : leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib input.displacement
  · simp only [leaRetireValue_matches _ _ _ _ _ _ _ _ _ _ _ (legal fault)
      saved address relative validDirect]
  · rfl

end IA64.IA32Logic

namespace IA64.IA32Logic

def leaInstructionWidths (input : LeaInputs) : List Nat :=
  leaFetchWidths input.prefixes
    (input.location.code32 != (processPrefixes prefixStep input.prefixes 0xff00).getLsbD 4)
    input.modrm input.sib

def cLeaFromBytes (input : LeaInputs) (subsequent : Bool) (pageOffset : BitVec 12)
    (checks : Nat → Nat → FetchChecks) : LeaOutcome :=
  cLeaInstruction input subsequent pageOffset
    (buildFetchAttempts subsequent checks 0 (leaInstructionWidths input))

theorem leaFromBytes_matches (input : LeaInputs) (subsequent : Bool) (pageOffset : BitVec 12)
    (checks : Nat → Nat → FetchChecks)
    (legal : leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes)
    (saved : input.location.savedPc ≠ -1)
    (address : input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32)
    (relative : input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32)
    (validDirect : input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) :
    cLeaFromBytes input subsequent pageOffset checks =
      leaInstructionSpecWithPlan input subsequent pageOffset
        (fetchWidthSpec subsequent checks 0 (leaInstructionWidths input)) := by
  rw [cLeaFromBytes, leaInstruction_matches _ _ _ _ legal saved address relative validDirect]
  unfold leaInstructionSpec
  rw [← fetchPlan_matches, fetchWidths_matches]

end IA64.IA32Logic

namespace IA64.IA32Logic

structure LeaFetchState where
  descriptor : BitVec 32
  cr0 : BitVec 64
  cr4 : BitVec 64
  within : Bool
  span : Bool
  instructionBreakpoint : Bool

def cLeaFetchFault (input : LeaInputs) (fetch : LeaFetchState) : BitVec 32 :=
  let allowed := (cFetchAllowed fetch.descriptor input.flags input.tb.flags fetch.cr0 fetch.cr4
    (if fetch.within then 1 else 0) (if fetch.span then 1 else 0)).getLsbD 0
  cFetchFault input.psr input.flags (if fetch.instructionBreakpoint then 1 else 0)
    (if allowed then 1 else 0)

def leaFetchFaultSpec (input : LeaInputs) (fetch : LeaFetchState) : BitVec 32 :=
  fetchFault input.psr input.flags fetch.instructionBreakpoint
    (fetchAllowed fetch.descriptor input.flags input.tb.flags fetch.cr0 fetch.cr4 fetch.within fetch.span)

theorem leaFetchFault_matches (input : LeaInputs) (fetch : LeaFetchState) :
    cLeaFetchFault input fetch = leaFetchFaultSpec input fetch := by
  simp only [cLeaFetchFault, leaFetchFaultSpec, fetchAllowed_matches, fetchFault_matches]

-- The code-fetch helper clears per-instruction data breakpoint state.
-- LEA emits no data-memory operation that could repopulate it.
def withLeaFetchResult (input : LeaInputs) (vector : BitVec 32) : LeaInputs :=
  {input with location := { input.location with fetchAdmitted := vector == 0 }, breakpoints := 0}

def cLeaWithFetch (input : LeaInputs) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks) : LeaOutcome :=
  cLeaFromBytes (withLeaFetchResult input (cLeaFetchFault input fetch)) subsequent pageOffset checks

def leaWithFetchSpec (input : LeaInputs) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks) : LeaOutcome :=
  let admitted := withLeaFetchResult input (leaFetchFaultSpec input fetch)
  leaInstructionSpecWithPlan admitted subsequent pageOffset
    (fetchWidthSpec subsequent checks 0 (leaInstructionWidths admitted))

theorem leaWithFetch_matches (input : LeaInputs) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks)
    (legal : leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes)
    (saved : input.location.savedPc ≠ -1)
    (address : input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32)
    (relative : input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32)
    (validDirect : input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) :
    cLeaWithFetch input fetch subsequent pageOffset checks =
      leaWithFetchSpec input fetch subsequent pageOffset checks := by
  unfold cLeaWithFetch leaWithFetchSpec
  rw [leaFetchFault_matches]
  exact leaFromBytes_matches _ _ _ _ legal saved address relative validDirect

end IA64.IA32Logic

namespace IA64.IA32Logic

open IA64GenericTail (Abi Ref)
open IA64HelperEmitters (Host)

structure LeaEmitterInput where
  location : FlagContext
  tb : LeaTBContext
  exit : LeaExitPublication
  cpuEip : Ref
  nextEip : Ref
  ccDirty : Bool
  cc : BitVec 32
  canExtract : Nat → Bool

def cLeaRawPublication (host : Host) (abi : Abi) (site : Nat) (emitter : LeaEmitterInput)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (disp : BitVec 32) : Option LeaPublished :=
  let scan := processPrefixes cPrefixStep prefixes 0xff00
  let code32 := emitter.location.code32
  let address32 := code32 != scan.getLsbD 4
  let form := cLeaForm 0x8d modrm (if code32 then 1 else 0)
    (if scan.getLsbD 3 then 1 else 0) (if scan.getLsbD 2 then 1 else 0)
  let parts := cAddressParts modrm sib disp (if address32 then 1 else 0)
  let endPc := cFlagAdvance prefixes emitter.location.linearPc + (leaOperandBytes parts).zeroExtend 64
  cLeaPublished host abi site emitter.location emitter.tb emitter.exit emitter.cpuEip emitter.nextEip
    emitter.ccDirty emitter.cc emitter.canExtract form address32 parts endPc

def leaRawPublicationSpec (abi : Abi) (site : Nat) (emitter : LeaEmitterInput)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (disp : BitVec 32) : Option LeaPublished :=
  let scan := processPrefixes prefixStep prefixes 0xff00
  let code32 := emitter.location.code32
  let address32 := code32 != scan.getLsbD 4
  let form := leaForm 0x8d modrm code32 (scan.getLsbD 3) (scan.getLsbD 2)
  let parts := addressParts modrm sib disp address32
  let endPc := emitter.location.linearPc + BitVec.ofNat 64 (prefixes.length + 1) +
    (leaOperandBytesSpec address32 modrm sib).zeroExtend 64
  leaPublishedSpec abi site emitter.location emitter.tb emitter.exit emitter.cpuEip emitter.nextEip
    emitter.ccDirty emitter.cc emitter.canExtract form address32 parts endPc

theorem leaRawPublication_matches (host : Host) (abi : Abi) (site : Nat) (emitter : LeaEmitterInput)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (disp : BitVec 32) :
    cLeaRawPublication host abi site emitter prefixes modrm sib disp =
      leaRawPublicationSpec abi site emitter prefixes modrm sib disp := by
  simp only [cLeaRawPublication, leaRawPublicationSpec, processPrefixes_matches,
    leaForm_matches, addressParts_matches, flagAdvance_matches,
    leaOperandBytes_matches, leaPublished_matches]

end IA64.IA32Logic

namespace IA64.IA32Logic

open IA64GenericTail (Abi)
open IA64HelperEmitters (Host)

private def leaDataOnly : LeaInstructionOp → Option LeaOp
  | .data op => some op
  | _ => none

def leaPublishedRegisters (source : LeaTemps) (published : LeaPublished) :
    BitVec 3 → BitVec 64 :=
  ((published.instruction.filterMap leaDataOnly).foldl LeaOp.run source).regs

private theorem leaNoData {α : Type} (xs : List α) :
    xs.filterMap (fun _ => none) = ([] : List LeaOp) :=
  List.filterMap_eq_nil_iff.mpr (fun _ _ => rfl)

private theorem leaInstructionDataOnly (host : Host) (abi : Abi) (site : Nat)
    (emitter : LeaEmitterInput) (form : BitVec 16) (address32 : Bool) (parts nextPc : BitVec 64)
    (source : LeaTemps) :
    (cLeaPublished host abi site emitter.location emitter.tb emitter.exit emitter.cpuEip emitter.nextEip
      emitter.ccDirty emitter.cc emitter.canExtract form address32 parts nextPc).map
      (leaPublishedRegisters source) =
    (cLeaDataOps emitter.canExtract form address32 parts).map
      (fun sequence => (sequence.foldl LeaOp.run source).regs) := by
  unfold cLeaPublished
  cases cLeaDataOps emitter.canExtract form address32 parts with
  | none => rfl
  | some sequence =>
    cases cLeaCompletionArgument emitter.location emitter.cpuEip emitter.nextEip nextPc
    cases emitter.ccDirty <;>
      simp [leaPublishedRegisters, cLeaAdmittedTrace, leaDataOnly, List.filterMap_map,
        Function.comp_def, leaNoData]

private theorem leaOperandFormWidth (addressReg : BitVec 8) (code32 override locked : Bool)
    (admitted : (leaForm 0x8d addressReg code32 override locked).getLsbD 5 = true) :
    (leaForm 0x8d addressReg code32 override locked).extractLsb' 3 2 = 1 ∨
      (leaForm 0x8d addressReg code32 override locked).extractLsb' 3 2 = 2 := by
  dsimp only [leaForm] at *
  bv_decide

theorem leaRawPublicationRegisters_matches (host : Host) (abi : Abi) (site : Nat)
    (emitter : LeaEmitterInput) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (disp : BitVec 32) (source : LeaTemps) :
    (cLeaRawPublication host abi site emitter prefixes modrm sib disp).map
      (leaPublishedRegisters source) =
    let scan := processPrefixes prefixStep prefixes 0xff00
    let code32 := emitter.location.code32
    let address32 := code32 != scan.getLsbD 4
    leaWriteSpec source.regs (leaForm 0x8d modrm code32 (scan.getLsbD 3) (scan.getLsbD 2))
      address32 (addressParts modrm sib disp address32) := by
  simp only [cLeaRawPublication, processPrefixes_matches, leaForm_matches, addressParts_matches,
    leaInstructionDataOnly]
  generalize (processPrefixes prefixStep prefixes 0xff00) = scan
  let decoded := leaForm 0x8d modrm emitter.location.code32 (scan.getLsbD 3) (scan.getLsbD 2)
  let address32 := emitter.location.code32 != scan.getLsbD 4
  let parts := addressParts modrm sib disp address32
  change (cLeaDataOps emitter.canExtract decoded address32 parts).map _ =
    leaWriteSpec source.regs decoded address32 parts
  by_cases enabled : decoded.getLsbD 5 = true
  · by_cases locked : decoded.getLsbD 6 = false
    · have width := leaOperandFormWidth modrm emitter.location.code32
        (scan.getLsbD 3) (scan.getLsbD 2) enabled
      rw [leaDataOps_run _ _ _ _ _ enabled locked width]
      rw [leaWriteSpec]
      have destination : registerIndex (decoded.extractLsb' 3 2) (decoded.extractLsb' 0 3) =
          decoded.extractLsb' 0 3 := by
        change decoded.extractLsb' 3 2 = 1 ∨ decoded.extractLsb' 3 2 = 2 at width
        rcases width with word | dword
        · rw [word]
          rfl
        · rw [dword]
          rfl
      simp only [enabled, locked, Bool.not_false, Bool.and_self, if_true, destination, truncateSpec,
        rawTruncation16, rawTruncation32]
    · have lockedTrue : decoded.getLsbD 6 = true := by cases h : decoded.getLsbD 6 <;> simp_all
      simp only [cLeaDataOps, leaWriteSpec, lockedTrue, Bool.not_true, Bool.and_false,
        Bool.false_eq_true, if_false, Option.map]
  · have disabled : decoded.getLsbD 5 = false := by cases h : decoded.getLsbD 5 <;> simp_all
    simp only [cLeaDataOps, leaWriteSpec, disabled, Bool.false_and, Bool.false_eq_true, if_false,
      Option.map]

-- Scope: ordinary legacy entry with a saved translation PC and a
-- representable 16-bit relative continuation on any unmasked direct edge.
-- SDM Vol. 4 pp. 4:258–259. The state models defined IA-32 entry, with
-- the mapped register values ordinary and the active code fetch supplied
-- through the segmentation and translation checks. Vol. 1 §6.2.4.3
-- leaves entry with NaT in any mapped IA-32 state undefined.
theorem leaRawFrontendProjection :
(∀ (input : LeaInputs) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks),
    (leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes) →
    input.location.savedPc ≠ -1 →
    input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32 →
    (input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32) →
    (input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) →
    cLeaWithFetch input fetch subsequent pageOffset checks =
      leaWithFetchSpec input fetch subsequent pageOffset checks) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (emitter : LeaEmitterInput) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (disp : BitVec 32) (source : LeaTemps),
    cLeaRawPublication host abi site emitter prefixes modrm sib disp =
      leaRawPublicationSpec abi site emitter prefixes modrm sib disp ∧
    (cLeaRawPublication host abi site emitter prefixes modrm sib disp).map
      (leaPublishedRegisters source) =
    let scan := processPrefixes prefixStep prefixes 0xff00
    let code32 := emitter.location.code32
    let address32 := code32 != scan.getLsbD 4
    leaWriteSpec source.regs (leaForm 0x8d modrm code32 (scan.getLsbD 3) (scan.getLsbD 2))
      address32 (addressParts modrm sib disp address32)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (disp : BitVec 32),
    (cLeaRawFault code32 prefixes modrm sib disp).map (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaRawFaultSpec code32 prefixes modrm sib disp).map (fun (iim, code) => leaInterceptSpec abi site iim code)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat),
    cLeaGP host abi site = leaGPSpec abi site) := by
  refine ⟨leaWithFetch_matches, ?_, ?_, leaGP_matches⟩
  · intro host abi site emitter prefixes modrm sib disp source
    exact ⟨leaRawPublication_matches _ _ _ _ _ _ _ _,
      leaRawPublicationRegisters_matches _ _ _ _ _ _ _ _ _⟩
  · intro host abi site code32 prefixes modrm sib disp
    simp only [leaRawFault_matches, leaInterceptPublication]

theorem leaScopedFrontend :
((((((∀ (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
  (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs) ∧
(∀ (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement position : BitVec 32),
    flagLegacyPrefixes prefixes → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    cLeaContinuation location code32 prefixes modrm sib displacement =
      sequentialEipSpec position prefixes (leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8) (displacement : BitVec 32)
    (bytes : BitVec 64), segment.msb = true ∨ segment < 6 →
    (cLeaFault data32 address32 prefixLength prefixBits segment modrm sib displacement bytes).map
      (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaFaultSpec data32 address32 prefixLength prefixBits segment modrm sib bytes).map
      (fun (iim, code) => leaInterceptSpec abi site iim code))) ∧
(∀ (canExtract : Nat → Bool) (temps : LeaTemps) (form : BitVec 16)
    (address32 : Bool) (parts : BitVec 64),
    form.getLsbD 5 = true → form.getLsbD 6 = false →
    (form.extractLsb' 3 2 = 1 ∨ form.extractLsb' 3 2 = 2) →
    (cLeaDataOps canExtract form address32 parts).map
      (fun seq => (seq.foldl LeaOp.run temps).regs) =
      some fun readReg =>
        let dest := form.extractLsb' 0 3
        let word := effectiveOffsetSpec temps.regs parts
        let narrowed := if address32 then word &&& 0xffffffff else word &&& 0xffff
        if readReg = dest then writeRegister (form.extractLsb' 3 2) dest (temps.regs dest) narrowed
        else temps.regs readReg) ∧
(∀ (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (displacement : BitVec 32),
    cLeaRawFault code32 prefixes modrm sib displacement =
      leaRawFaultSpec code32 prefixes modrm sib displacement)) ∧
(∀ (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement flags position : BitVec 32) (psr : BitVec 64) (breakpoints : BitVec 32)
    (gprs : BitVec 3 → BitVec 64), flagLegacyPrefixes prefixes →
    prefixes.length + 7 ≤ 15 → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    (location.pcRelative = true → tb.directJumps = true →
      tb.samePage = true → location.code32 = false →
      sequentialEipSpec position prefixes
        (leaOperandBytesSpec (location.code32 != prefixes.contains 0x67) modrm sib) < 0x10000) →
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaRetireSpec location tb prefixes modrm sib displacement flags position psr breakpoints gprs)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (location : FlagContext)
    (tb : LeaTBContext) (publication : LeaExitPublication) (cpuEip temporary : IA64GenericTail.Ref)
    (ccDirty : Bool) (cc : BitVec 32) (hasExtract : Nat → Bool) (form : BitVec 16)
    (address32 : Bool) (parts nextPc : BitVec 64),
    cLeaPublished host abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc =
    leaPublishedSpec abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc) ∧
(∀ (location : FlagContext) (cpuEip temporary : IA64GenericTail.Ref) (nextPc : BitVec 64),
    evalLeaCompletionArgument location cpuEip temporary nextPc =
      if location.savedPc = -1 then location.storedEip.setWidth 32
      else if location.pcRelative then (cRelativeEip nextPc location.savedPc location.storedEip).setWidth 32
      else cAbsoluteEip nextPc location.csBase)) ∧
((∀ (input : LeaInputs) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks),
    (leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes) →
    input.location.savedPc ≠ -1 →
    input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32 →
    (input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32) →
    (input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) →
    cLeaWithFetch input fetch subsequent pageOffset checks =
      leaWithFetchSpec input fetch subsequent pageOffset checks) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (emitter : LeaEmitterInput) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (disp : BitVec 32) (source : LeaTemps),
    cLeaRawPublication host abi site emitter prefixes modrm sib disp =
      leaRawPublicationSpec abi site emitter prefixes modrm sib disp ∧
    (cLeaRawPublication host abi site emitter prefixes modrm sib disp).map
      (leaPublishedRegisters source) =
    let scan := processPrefixes prefixStep prefixes 0xff00
    let code32 := emitter.location.code32
    let address32 := code32 != scan.getLsbD 4
    leaWriteSpec source.regs (leaForm 0x8d modrm code32 (scan.getLsbD 3) (scan.getLsbD 2))
      address32 (addressParts modrm sib disp address32)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (disp : BitVec 32),
    (cLeaRawFault code32 prefixes modrm sib disp).map (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaRawFaultSpec code32 prefixes modrm sib disp).map (fun (iim, code) => leaInterceptSpec abi site iim code)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat),
    cLeaGP host abi site = leaGPSpec abi site)) :=
  ⟨leaRegisterResultAndFullPublication, leaRawFrontendProjection⟩

end IA64.IA32Logic

namespace IA64.IA32Logic

open IA64GenericTail (Abi Operation Ref)
open IA64HelperEmitters (Host)

structure LeaFrontendOptions where
  exit : LeaExitPublication
  cpuEip : Ref
  nextEip : Ref
  ccDirty : Bool
  cc : BitVec 32
  canExtract : Nat → Bool

private def leaEmitterFor (input : LeaInputs) (options : LeaFrontendOptions) : LeaEmitterInput :=
  ⟨input.location, input.tb, options.exit, options.cpuEip, options.nextEip,
    options.ccDirty, options.cc, options.canExtract⟩

private def leaSourceRegisters (input : LeaInputs) : LeaTemps := ⟨input.gprs, 0, 0⟩

structure LeaFrontendObservation where
  outcome : LeaOutcome
  ordinaryIR : Option LeaPublished
  registerResult : Option (BitVec 3 → BitVec 64)
  typedIntercept : Option (List Operation)

def cLeaFrontendObservation (host : Host) (abi : Abi) (site : Nat) (input : LeaInputs)
    (options : LeaFrontendOptions) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks) : LeaFrontendObservation :=
  let status := cLeaWithFetch input fetch subsequent pageOffset checks
  match status with
  | .retired _ =>
    let publication := cLeaRawPublication host abi site (leaEmitterFor input options)
      input.prefixes input.modrm input.sib input.displacement
    ⟨status, publication, publication.map (leaPublishedRegisters (leaSourceRegisters input)), none⟩
  | .intercept iim code => ⟨status, none, none, some (cLeaIntercept host abi site iim code)⟩
  | _ => ⟨status, none, none, none⟩

def leaFrontendObservationSpec (abi : Abi) (site : Nat) (input : LeaInputs)
    (options : LeaFrontendOptions) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks) : LeaFrontendObservation :=
  let status := leaWithFetchSpec input fetch subsequent pageOffset checks
  match status with
  | .retired _ =>
    let publication := leaRawPublicationSpec abi site (leaEmitterFor input options)
      input.prefixes input.modrm input.sib input.displacement
    let scan := processPrefixes prefixStep input.prefixes 0xff00
    let code32 := input.location.code32
    let address32 := code32 != scan.getLsbD 4
    let registers := leaWriteSpec input.gprs (leaForm 0x8d input.modrm code32 (scan.getLsbD 3) (scan.getLsbD 2))
      address32 (addressParts input.modrm input.sib input.displacement address32)
    ⟨status, publication, registers, none⟩
  | .intercept iim code => ⟨status, none, none, some (leaInterceptSpec abi site iim code)⟩
  | _ => ⟨status, none, none, none⟩

theorem leaFrontendObservation_matches (host : Host) (abi : Abi) (site : Nat)
    (input : LeaInputs) (options : LeaFrontendOptions) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks)
    (legal : leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes)
    (saved : input.location.savedPc ≠ -1)
    (address : input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32)
    (relative : input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32)
    (validDirect : input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) :
    cLeaFrontendObservation host abi site input options fetch subsequent pageOffset checks =
      leaFrontendObservationSpec abi site input options fetch subsequent pageOffset checks := by
  simp only [cLeaFrontendObservation, leaFrontendObservationSpec,
    leaWithFetch_matches _ _ _ _ _ legal saved address relative validDirect]
  cases leaWithFetchSpec input fetch subsequent pageOffset checks <;>
    try rfl
  · simp only [leaInterceptPublication]
  · rw [leaRawPublicationRegisters_matches, leaRawPublication_matches]
    rfl

theorem leaScopedFrontendJoined :
(((((((∀ (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
  (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs) ∧
(∀ (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement position : BitVec 32),
    flagLegacyPrefixes prefixes → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    cLeaContinuation location code32 prefixes modrm sib displacement =
      sequentialEipSpec position prefixes (leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8) (displacement : BitVec 32)
    (bytes : BitVec 64), segment.msb = true ∨ segment < 6 →
    (cLeaFault data32 address32 prefixLength prefixBits segment modrm sib displacement bytes).map
      (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaFaultSpec data32 address32 prefixLength prefixBits segment modrm sib bytes).map
      (fun (iim, code) => leaInterceptSpec abi site iim code))) ∧
(∀ (canExtract : Nat → Bool) (temps : LeaTemps) (form : BitVec 16)
    (address32 : Bool) (parts : BitVec 64),
    form.getLsbD 5 = true → form.getLsbD 6 = false →
    (form.extractLsb' 3 2 = 1 ∨ form.extractLsb' 3 2 = 2) →
    (cLeaDataOps canExtract form address32 parts).map
      (fun seq => (seq.foldl LeaOp.run temps).regs) =
      some fun readReg =>
        let dest := form.extractLsb' 0 3
        let word := effectiveOffsetSpec temps.regs parts
        let narrowed := if address32 then word &&& 0xffffffff else word &&& 0xffff
        if readReg = dest then writeRegister (form.extractLsb' 3 2) dest (temps.regs dest) narrowed
        else temps.regs readReg) ∧
(∀ (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (displacement : BitVec 32),
    cLeaRawFault code32 prefixes modrm sib displacement =
      leaRawFaultSpec code32 prefixes modrm sib displacement)) ∧
(∀ (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement flags position : BitVec 32) (psr : BitVec 64) (breakpoints : BitVec 32)
    (gprs : BitVec 3 → BitVec 64), flagLegacyPrefixes prefixes →
    prefixes.length + 7 ≤ 15 → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    (location.pcRelative = true → tb.directJumps = true →
      tb.samePage = true → location.code32 = false →
      sequentialEipSpec position prefixes
        (leaOperandBytesSpec (location.code32 != prefixes.contains 0x67) modrm sib) < 0x10000) →
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaRetireSpec location tb prefixes modrm sib displacement flags position psr breakpoints gprs)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (location : FlagContext)
    (tb : LeaTBContext) (publication : LeaExitPublication) (cpuEip temporary : IA64GenericTail.Ref)
    (ccDirty : Bool) (cc : BitVec 32) (hasExtract : Nat → Bool) (form : BitVec 16)
    (address32 : Bool) (parts nextPc : BitVec 64),
    cLeaPublished host abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc =
    leaPublishedSpec abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc) ∧
(∀ (location : FlagContext) (cpuEip temporary : IA64GenericTail.Ref) (nextPc : BitVec 64),
    evalLeaCompletionArgument location cpuEip temporary nextPc =
      if location.savedPc = -1 then location.storedEip.setWidth 32
      else if location.pcRelative then (cRelativeEip nextPc location.savedPc location.storedEip).setWidth 32
      else cAbsoluteEip nextPc location.csBase)) ∧
((∀ (input : LeaInputs) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks),
    (leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes) →
    input.location.savedPc ≠ -1 →
    input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32 →
    (input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32) →
    (input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) →
    cLeaWithFetch input fetch subsequent pageOffset checks =
      leaWithFetchSpec input fetch subsequent pageOffset checks) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (emitter : LeaEmitterInput) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (disp : BitVec 32) (source : LeaTemps),
    cLeaRawPublication host abi site emitter prefixes modrm sib disp =
      leaRawPublicationSpec abi site emitter prefixes modrm sib disp ∧
    (cLeaRawPublication host abi site emitter prefixes modrm sib disp).map
      (leaPublishedRegisters source) =
    let scan := processPrefixes prefixStep prefixes 0xff00
    let code32 := emitter.location.code32
    let address32 := code32 != scan.getLsbD 4
    leaWriteSpec source.regs (leaForm 0x8d modrm code32 (scan.getLsbD 3) (scan.getLsbD 2))
      address32 (addressParts modrm sib disp address32)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (disp : BitVec 32),
    (cLeaRawFault code32 prefixes modrm sib disp).map (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaRawFaultSpec code32 prefixes modrm sib disp).map (fun (iim, code) => leaInterceptSpec abi site iim code)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat),
    cLeaGP host abi site = leaGPSpec abi site))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (input : LeaInputs) (options : LeaFrontendOptions) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks),
    (leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes) →
    input.location.savedPc ≠ -1 →
    input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32 →
    (input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32) →
    (input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) →
    cLeaFrontendObservation host abi site input options fetch subsequent pageOffset checks =
      leaFrontendObservationSpec abi site input options fetch subsequent pageOffset checks) ∧
(∀ (location : FlagContext) (tb : LeaTBContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement flags : BitVec 32)
    (psr : BitVec 64) (breakpoints : BitVec 32) (gprs : BitVec 3 → BitVec 64),
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaDecodedRetirementSpec location tb prefixes modrm sib displacement flags psr breakpoints gprs) ∧
(∀ (context : FlagContext) (base position : BitVec 32),
    (ia32FreshLocation context base position).savedPc ≠ -1 ∧
    position = (ia32FreshLocation context base position).linearPc.setWidth 32 -
      (ia32FreshLocation context base position).csBase.setWidth 32 ∧
    (ia32FreshLocation context base position).storedEip.setWidth 32 =
      (ia32FreshLocation context base position).savedPc.setWidth 32 -
        (ia32FreshLocation context base position).csBase.setWidth 32) := by
  refine ⟨leaScopedFrontend, leaFrontendObservation_matches, leaDecodedRetirement_matches, ?_⟩
  intro context base position
  exact ⟨ia32FreshLocation_saved _ _ _, ia32FreshLocation_offset _ _ _, ia32FreshLocation_relative _ _ _⟩

end IA64.IA32Logic

namespace IA64.IA32Logic

structure LeaProductionEntry where
  base : BitVec 32
  firstPc : BitVec 32
  previousWidths : List Nat
  savedWidths : List Nat
  cflags : BitVec 32

private def leaProductionNextPc (input : LeaInputs) (location : FlagContext) : BitVec 64 :=
  let scan := processPrefixes cPrefixStep input.prefixes 0xff00
  let address32 := location.code32 != scan.getLsbD 4
  let parts := cAddressParts input.modrm input.sib input.displacement (if address32 then 1 else 0)
  cFlagAdvance input.prefixes location.linearPc + (leaOperandBytes parts).zeroExtend 64

def leaProductionInput (input : LeaInputs) (entry : LeaProductionEntry) : LeaInputs :=
  let current := ia32SavedPc entry.firstPc entry.previousWidths
  let saved := ia32SavedPc entry.firstPc entry.savedWidths
  let loc := withIa32TBCflags input.location entry.cflags
  let location := { loc with
    ia32 := input.psr.getLsbD 34
    psrDfh := input.psr.getLsbD 19
    code32 := input.tb.flags.getLsbD 4
    linearPc := current
    savedPc := saved
    csBase := entry.base.zeroExtend 64 }
  let nextPc := leaProductionNextPc input location
  { input with
    location := location
    tb := { input.tb with
      samePage := (cIa32SameTBPage (entry.firstPc.zeroExtend 64) nextPc).getLsbD 0
      directJumps := (cIa32CanChain entry.cflags input.tb.flags).getLsbD 0 }
    previousPosition := current.setWidth 32 - entry.base }

def leaProductionOptions (input : LeaInputs) (entry : LeaProductionEntry)
    (options : LeaFrontendOptions) : LeaFrontendOptions :=
  let prepared := leaProductionInput input entry
  let nextPc := leaProductionNextPc input prepared.location
  let narrowed := cFlagExitEip prepared.location.code32 true
    (cAbsoluteEip nextPc prepared.location.csBase)
  let destination := (entry.base + narrowed).zeroExtend 64
  let exit := {options.exit with
    noGotoTb := (cIa32NoGotoTb entry.cflags).getLsbD 0
    destinationPage := (cIa32SameTBPage (entry.firstPc.zeroExtend 64) destination).getLsbD 0
    options := { options.exit.options with noGotoPtr := (cIa32NoGotoPtr entry.cflags).getLsbD 0 } }
  { options with exit := exit }

theorem leaProductionEntryFacts (input : LeaInputs) (entry : LeaProductionEntry)
    (cflags : Ia32TBCflags entry.cflags) (widths : ∀ width ∈ entry.savedWidths, width ≤ 15)
    (count : entry.savedWidths.length ≤ 512) :
    let prepared := leaProductionInput input entry
    prepared.location.pcRelative = false ∧ prepared.location.savedPc ≠ -1 ∧
      prepared.previousPosition = prepared.location.linearPc.setWidth 32 - prepared.location.csBase.setWidth 32 := by
  unfold leaProductionInput
  dsimp only
  refine ⟨ia32TBCflagsContext _ _ cflags, ia32SequentialSavedPc _ _ widths count, ?_⟩
  have baseWidth : (entry.base.zeroExtend 64).setWidth 32 = entry.base := by
    generalize entry.base = base
    bv_decide
  rw [baseWidth]

end IA64.IA32Logic

namespace IA64.IA32Logic

private theorem leaPrefixLowState (prefixes : List (BitVec 8)) (x y : BitVec 32)
    (same : x.extractLsb' 0 8 = y.extractLsb' 0 8) :
    (processPrefixes prefixStep prefixes x).extractLsb' 0 8 =
      (processPrefixes prefixStep prefixes y).extractLsb' 0 8 := by
  induction prefixes generalizing x y with
  | nil => exact same
  | cons byte tail ih =>
    apply ih
    dsimp only
    rw [same]
    generalize y.extractLsb' 0 8 = flags
    generalize x.extractLsb' 8 8 = xs
    generalize y.extractLsb' 8 8 = ys
    dsimp only [prefixStep]
    bv_decide

theorem leaRegisterSpecInitialSegment (location : FlagContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (disp : BitVec 32) (regs : BitVec 3 → BitVec 64) :
    leaDecodedRegistersSpec location prefixes modrm sib disp regs =
    let scan := processPrefixes prefixStep prefixes 0xff00
    let address32 := location.code32 != scan.getLsbD 4
    leaWriteSpec regs
      (leaForm 0x8d modrm location.code32 (scan.getLsbD 3) (scan.getLsbD 2))
      address32 (addressParts modrm sib disp address32) := by
  have same := leaPrefixLowState prefixes 0 0xff00 rfl
  unfold leaDecodedRegistersSpec
  dsimp only
  generalize processPrefixes prefixStep prefixes 0 = first at same ⊢
  generalize processPrefixes prefixStep prefixes 0xff00 = second at same ⊢
  have lock : first.getLsbD 2 = second.getLsbD 2 := by bv_decide
  have data : first.getLsbD 3 = second.getLsbD 3 := by bv_decide
  have addr : first.getLsbD 4 = second.getLsbD 4 := by bv_decide
  rw [lock, data, addr]

end IA64.IA32Logic

namespace IA64.IA32Logic

open IA64GenericTail (Abi)
open IA64HelperEmitters (Host)

theorem leaProductionFrontend_matches (host : Host) (abi : Abi) (site : Nat)
    (input : LeaInputs) (entry : LeaProductionEntry) (options : LeaFrontendOptions)
    (fetch : LeaFetchState) (subsequent : Bool) (offset : BitVec 12) (checks : Nat → Nat → FetchChecks)
    (cflags : Ia32TBCflags entry.cflags) (widths : ∀ width ∈ entry.savedWidths, width ≤ 15)
    (count : entry.savedWidths.length ≤ 512)
    (legal : leaRawFaultSpec (leaProductionInput input entry).location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes) :
    cLeaFrontendObservation host abi site (leaProductionInput input entry) (leaProductionOptions input entry options) fetch subsequent offset checks =
      leaFrontendObservationSpec abi site (leaProductionInput input entry) (leaProductionOptions input entry options) fetch subsequent offset checks := by
  obtain ⟨absMode, saved, position⟩ := leaProductionEntryFacts input entry cflags widths count
  exact leaFrontendObservation_matches _ _ _ _ _ _ _ _ _ legal saved position
    (by simp [absMode]) (by simp [absMode])

theorem leaScopedProduction :
((((((((∀ (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
  (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs) ∧
(∀ (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement position : BitVec 32),
    flagLegacyPrefixes prefixes → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    cLeaContinuation location code32 prefixes modrm sib displacement =
      sequentialEipSpec position prefixes (leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8) (displacement : BitVec 32)
    (bytes : BitVec 64), segment.msb = true ∨ segment < 6 →
    (cLeaFault data32 address32 prefixLength prefixBits segment modrm sib displacement bytes).map
      (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaFaultSpec data32 address32 prefixLength prefixBits segment modrm sib bytes).map
      (fun (iim, code) => leaInterceptSpec abi site iim code))) ∧
(∀ (canExtract : Nat → Bool) (temps : LeaTemps) (form : BitVec 16)
    (address32 : Bool) (parts : BitVec 64),
    form.getLsbD 5 = true → form.getLsbD 6 = false →
    (form.extractLsb' 3 2 = 1 ∨ form.extractLsb' 3 2 = 2) →
    (cLeaDataOps canExtract form address32 parts).map
      (fun seq => (seq.foldl LeaOp.run temps).regs) =
      some fun readReg =>
        let dest := form.extractLsb' 0 3
        let word := effectiveOffsetSpec temps.regs parts
        let narrowed := if address32 then word &&& 0xffffffff else word &&& 0xffff
        if readReg = dest then writeRegister (form.extractLsb' 3 2) dest (temps.regs dest) narrowed
        else temps.regs readReg) ∧
(∀ (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (displacement : BitVec 32),
    cLeaRawFault code32 prefixes modrm sib displacement =
      leaRawFaultSpec code32 prefixes modrm sib displacement)) ∧
(∀ (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement flags position : BitVec 32) (psr : BitVec 64) (breakpoints : BitVec 32)
    (gprs : BitVec 3 → BitVec 64), flagLegacyPrefixes prefixes →
    prefixes.length + 7 ≤ 15 → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    (location.pcRelative = true → tb.directJumps = true →
      tb.samePage = true → location.code32 = false →
      sequentialEipSpec position prefixes
        (leaOperandBytesSpec (location.code32 != prefixes.contains 0x67) modrm sib) < 0x10000) →
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaRetireSpec location tb prefixes modrm sib displacement flags position psr breakpoints gprs)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (location : FlagContext)
    (tb : LeaTBContext) (publication : LeaExitPublication) (cpuEip temporary : IA64GenericTail.Ref)
    (ccDirty : Bool) (cc : BitVec 32) (hasExtract : Nat → Bool) (form : BitVec 16)
    (address32 : Bool) (parts nextPc : BitVec 64),
    cLeaPublished host abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc =
    leaPublishedSpec abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc) ∧
(∀ (location : FlagContext) (cpuEip temporary : IA64GenericTail.Ref) (nextPc : BitVec 64),
    evalLeaCompletionArgument location cpuEip temporary nextPc =
      if location.savedPc = -1 then location.storedEip.setWidth 32
      else if location.pcRelative then (cRelativeEip nextPc location.savedPc location.storedEip).setWidth 32
      else cAbsoluteEip nextPc location.csBase)) ∧
((∀ (input : LeaInputs) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks),
    (leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes) →
    input.location.savedPc ≠ -1 →
    input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32 →
    (input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32) →
    (input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) →
    cLeaWithFetch input fetch subsequent pageOffset checks =
      leaWithFetchSpec input fetch subsequent pageOffset checks) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (emitter : LeaEmitterInput) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (disp : BitVec 32) (source : LeaTemps),
    cLeaRawPublication host abi site emitter prefixes modrm sib disp =
      leaRawPublicationSpec abi site emitter prefixes modrm sib disp ∧
    (cLeaRawPublication host abi site emitter prefixes modrm sib disp).map
      (leaPublishedRegisters source) =
    let scan := processPrefixes prefixStep prefixes 0xff00
    let code32 := emitter.location.code32
    let address32 := code32 != scan.getLsbD 4
    leaWriteSpec source.regs (leaForm 0x8d modrm code32 (scan.getLsbD 3) (scan.getLsbD 2))
      address32 (addressParts modrm sib disp address32)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (disp : BitVec 32),
    (cLeaRawFault code32 prefixes modrm sib disp).map (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaRawFaultSpec code32 prefixes modrm sib disp).map (fun (iim, code) => leaInterceptSpec abi site iim code)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat),
    cLeaGP host abi site = leaGPSpec abi site))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (input : LeaInputs) (options : LeaFrontendOptions) (fetch : LeaFetchState) (subsequent : Bool)
    (pageOffset : BitVec 12) (checks : Nat → Nat → FetchChecks),
    (leaRawFaultSpec input.location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes) →
    input.location.savedPc ≠ -1 →
    input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32 →
    (input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 =
        input.location.savedPc.setWidth 32 - input.location.csBase.setWidth 32) →
    (input.location.pcRelative = true → input.tb.directJumps = true →
      input.tb.samePage = true → input.location.code32 = false →
      sequentialEipSpec input.previousPosition input.prefixes
        (leaOperandBytesSpec (input.location.code32 != input.prefixes.contains 0x67)
          input.modrm input.sib) < 0x10000) →
    cLeaFrontendObservation host abi site input options fetch subsequent pageOffset checks =
      leaFrontendObservationSpec abi site input options fetch subsequent pageOffset checks) ∧
(∀ (location : FlagContext) (tb : LeaTBContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement flags : BitVec 32)
    (psr : BitVec 64) (breakpoints : BitVec 32) (gprs : BitVec 3 → BitVec 64),
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaDecodedRetirementSpec location tb prefixes modrm sib displacement flags psr breakpoints gprs) ∧
(∀ (context : FlagContext) (base position : BitVec 32),
    (ia32FreshLocation context base position).savedPc ≠ -1 ∧
    position = (ia32FreshLocation context base position).linearPc.setWidth 32 -
      (ia32FreshLocation context base position).csBase.setWidth 32 ∧
    (ia32FreshLocation context base position).storedEip.setWidth 32 =
      (ia32FreshLocation context base position).savedPc.setWidth 32 -
        (ia32FreshLocation context base position).csBase.setWidth 32)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (input : LeaInputs) (entry : LeaProductionEntry) (options : LeaFrontendOptions)
    (fetch : LeaFetchState) (subsequent : Bool) (offset : BitVec 12) (checks : Nat → Nat → FetchChecks),
    Ia32TBCflags entry.cflags → (∀ width ∈ entry.savedWidths, width ≤ 15) →
    entry.savedWidths.length ≤ 512 →
    (leaRawFaultSpec (leaProductionInput input entry).location.code32 input.prefixes input.modrm input.sib
      input.displacement = none → flagLegacyPrefixes input.prefixes) →
    cLeaFrontendObservation host abi site (leaProductionInput input entry) (leaProductionOptions input entry options) fetch subsequent offset checks =
      leaFrontendObservationSpec abi site (leaProductionInput input entry) (leaProductionOptions input entry options) fetch subsequent offset checks) :=
  ⟨leaScopedFrontendJoined, leaProductionFrontend_matches⟩

end IA64.IA32Logic
