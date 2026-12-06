/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64.IA32Logic

open IA64GenericTail (Abi)
open IA64HelperEmitters (Host)

inductive DirectionFlagOp where
  | clear
  | set

def DirectionFlagOp.opcode : DirectionFlagOp → BitVec 8
  | .clear => 0xfc
  | .set => 0xfd

def cDirectionStore : DirectionFlagOp → BitVec 32
  | .clear => cCLD
  | .set => cSTD

def directionStoreSpec : DirectionFlagOp → BitVec 32
  | .clear => 1
  | .set => -1

theorem directionStore_matches (op : DirectionFlagOp) :
    cDirectionStore op = directionStoreSpec op := by
  cases op <;> rfl

-- The ordinary translation preserves all other defined flags; common
-- instruction completion clears RF regardless of the selected direction.
theorem directionFlagRetire_matches (direction : DirectionFlagOp) (flags : BitVec 32)
    (ordinary : flagView flags) :
    cFlagControlRetire (flagControlOpcode direction.opcode) flags =
      sdmFlagResult direction.opcode flags :=
  sdmFlagResult_matches _ _ ordinary

def cDirectionLock (op : DirectionFlagOp) (data32 address32 : Bool) :
    Option (BitVec 64 × BitVec 32) :=
  cFlagLockRequest data32 address32 op.opcode

theorem directionLock_matches (op : DirectionFlagOp) (data32 address32 : Bool) :
    cDirectionLock op data32 address32 =
      some (op.opcode.setWidth 64, 0x1008 ||| (if data32 then 2 else 0) ||| (if address32 then 4 else 0)) := by
  rw [cDirectionLock, flagControlLock_matches]
  cases op <;> rfl

end IA64.IA32Logic

namespace IA64.IA32Logic

def cDirectionDecodeFault (op : DirectionFlagOp) (code32 : Bool)
    (prefixes : List (BitVec 8)) : Option (BitVec 64 × BitVec 32) :=
  let scan := processPrefixes cPrefixStep prefixes 0xff00
  let tag := cFlagControlSelect op.opcode (if scan.getLsbD 2 then 1 else 0)
  let data32 := code32 != scan.getLsbD 3
  let address32 := code32 != scan.getLsbD 4
  if tag.getLsbD 8 then
    some (cIllegalIim (op.opcode.setWidth 64) 1,
      cIllegalCode (BitVec.ofNat 5 prefixes.length) (if data32 then 1 else 0)
        (if address32 then 1 else 0) (scan.extractLsb' 0 3) (scan.extractLsb' 8 8))
  else none

def directionDecodeFaultSpec (op : DirectionFlagOp) (code32 : Bool)
    (prefixes : List (BitVec 8)) : Option (BitVec 64 × BitVec 32) :=
  let scan := processPrefixes prefixStep prefixes 0xff00
  if scan.getLsbD 2 then
    some (op.opcode.setWidth 64,
      illegalCode (BitVec.ofNat 5 prefixes.length) (code32 != scan.getLsbD 3)
        (code32 != scan.getLsbD 4) (scan.extractLsb' 0 3) (scan.extractLsb' 8 8))
  else none

private theorem directionSelectFault (op : DirectionFlagOp) (locked : Bool) :
    (cFlagControlSelect op.opcode (if locked then 1 else 0)).getLsbD 8 = locked := by
  cases op <;> cases locked <;> decide

private theorem directionIim (op : DirectionFlagOp) :
    cIllegalIim (op.opcode.setWidth 64) 1 = op.opcode.setWidth 64 := by
  rw [illegalIim_matches]
  cases op <;> decide

theorem directionDecodeFault_matches (op : DirectionFlagOp) (code32 : Bool)
    (prefixes : List (BitVec 8)) :
    cDirectionDecodeFault op code32 prefixes = directionDecodeFaultSpec op code32 prefixes := by
  simp only [cDirectionDecodeFault, directionDecodeFaultSpec, processPrefixes_matches,
    directionSelectFault, directionIim,
    illegalCode_matches _ _ _ _ _ (leaPrefixesPreserveSegment _ 0xff00 (Or.inl rfl))]

end IA64.IA32Logic

namespace IA64.IA32Logic

open IA64GenericTail (Abi Operation Ref)
open IA64HelperEmitters (Host)

inductive DirectionIROp where
  | call (op : Operation)
  | storeDirectionI32 (value : BitVec 32)
  | materializeCC (value : BitVec 32)
  | eip (op : LeaEipOp)
  deriving DecidableEq

def cDirectionPublication (op : DirectionFlagOp) (host : Host) (abi : Abi) (site : Nat)
    (next : Ref) (eip : List LeaEipOp) (ccDirty : Bool) (cc : BitVec 32) : List DirectionIROp :=
  let call (delta : Nat) (request : MovRequest) :=
    (cPublishMovHelper host abi (site + delta) request next).map DirectionIROp.call
  call 0 .ensureExclusive ++ call 1 .codeFetch ++ call 2 .disabledFp ++
    [.storeDirectionI32 (cDirectionStore op)] ++
    (if ccDirty then [.materializeCC cc] else []) ++ eip.map .eip ++ call 3 .complete

def directionPublicationSpec (op : DirectionFlagOp) (abi : Abi) (site : Nat)
    (next : Ref) (eip : List LeaEipOp) (ccDirty : Bool) (cc : BitVec 32) : List DirectionIROp :=
  (expectedMovHelper abi (site + 0) .ensureExclusive next).map .call ++
    (expectedMovHelper abi (site + 1) .codeFetch next).map .call ++
    (expectedMovHelper abi (site + 2) .disabledFp next).map .call ++
    [.storeDirectionI32 (directionStoreSpec op)] ++
    (if ccDirty then [.materializeCC cc] else []) ++ eip.map .eip ++
    (expectedMovHelper abi (site + 3) .complete next).map .call

theorem directionPublication_matches (op : DirectionFlagOp) (host : Host) (abi : Abi)
    (site : Nat) (next : Ref) (eip : List LeaEipOp) (ccDirty : Bool) (cc : BitVec 32) :
    cDirectionPublication op host abi site next eip ccDirty cc =
      directionPublicationSpec op abi site next eip ccDirty cc := by
  simp only [cDirectionPublication, directionPublicationSpec, movHelper_matches, directionStore_matches]

structure DirectionRetirement where
  flags : BitVec 32
  continuation : BitVec 32
  exit : Option (BitVec 32)
  debugCode : BitVec 32

def cDirectionRetire (op : DirectionFlagOp) (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (flags : BitVec 32) (psr : BitVec 64) : DirectionRetirement :=
  let code := cFlagControlSelect op.opcode 0
  let next := cSequentialEip location prefixes 0
  ⟨cFlagControlRetire code flags, next, cLeaTBExit location tb next,
    cCompleteDebug psr (cFlagControlMaterialized code flags) 0⟩

def directionRetireSpec (op : DirectionFlagOp) (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (flags position : BitVec 32) (psr : BitVec 64) : DirectionRetirement :=
  let next := sequentialEipSpec position prefixes 0
  ⟨sdmFlagResult op.opcode flags, next, leaTBExitActualSpec location tb next, completionDebug psr flags 0⟩

private theorem directionSelect_matches (op : DirectionFlagOp) :
    cFlagControlSelect op.opcode 0 = flagControlOpcode op.opcode := by
  cases op <;> decide

theorem directionRetire_matches (op : DirectionFlagOp) (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (flags position : BitVec 32) (psr : BitVec 64)
    (clean : flagView flags) (saved : location.savedPc ≠ -1)
    (address : position = location.linearPc.setWidth 32 - location.csBase.setWidth 32)
    (relative : location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) :
    cDirectionRetire op location tb prefixes flags psr =
      directionRetireSpec op location tb prefixes flags position psr := by
  simp only [cDirectionRetire, directionRetireSpec, directionSelect_matches,
    sequentialEip_matches _ _ _ _ saved address relative, sdmFlagResult_matches _ _ clean,
    flagControlDebug_matches, leaTBExitActual_matches]

end IA64.IA32Logic

namespace IA64.IA32Logic

inductive DirectionOutcome where
  | nativeDispatch
  | replayNextBlock
  | generalProtection
  | probeCodePage
  | checkedFetch
  | intercept (iim : BitVec 64) (code : BitVec 32)
  | disabledHighBank
  | retired (result : DirectionRetirement)

private def directionWidths (prefixes : List (BitVec 8)) : List Nat :=
  List.replicate (prefixes.length + 1) 1

def cDirectionInstruction (op : DirectionFlagOp) (input : LeaInputs) (fetch : LeaFetchState)
    (subsequent : Bool) (offset : BitVec 12) (checks : Nat → Nat → FetchChecks) : DirectionOutcome :=
  if !input.location.ia32 then .nativeDispatch
  else if (cIa32SplitBeforeFetch (if subsequent then 1 else 0) offset).getLsbD 0 then .replayNextBlock
  else
    let status := runFetchPlan cFetchAttempt (buildFetchAttempts subsequent checks 0 (directionWidths input.prefixes))
    if status = 1 then .replayNextBlock
    else if status = 2 then .generalProtection
    else if status = 3 then .probeCodePage
    else if cLeaFetchFault input fetch ≠ 0 then .checkedFetch
    else
      match cDirectionDecodeFault op input.location.code32 input.prefixes with
      | some (iim, code) => .intercept iim code
      | none =>
        if input.location.psrDfh then .disabledHighBank
        else .retired (cDirectionRetire op input.location input.tb input.prefixes input.flags input.psr)

def directionInstructionSpec (op : DirectionFlagOp) (input : LeaInputs) (fetch : LeaFetchState)
    (subsequent : Bool) (offset : BitVec 12) (checks : Nat → Nat → FetchChecks) : DirectionOutcome :=
  if !input.location.ia32 then .nativeDispatch
  else if ia32SplitBeforeFetchSpec subsequent offset then .replayNextBlock
  else
    let status := fetchWidthSpec subsequent checks 0 (directionWidths input.prefixes)
    if status = 1 then .replayNextBlock
    else if status = 2 then .generalProtection
    else if status = 3 then .probeCodePage
    else if leaFetchFaultSpec input fetch ≠ 0 then .checkedFetch
    else
      match directionDecodeFaultSpec op input.location.code32 input.prefixes with
      | some (iim, code) => .intercept iim code
      | none =>
        if input.location.psrDfh then .disabledHighBank
        else .retired (directionRetireSpec op input.location input.tb input.prefixes input.flags
          input.previousPosition input.psr)

theorem directionInstruction_matches (op : DirectionFlagOp) (input : LeaInputs) (fetch : LeaFetchState)
    (subsequent : Bool) (offset : BitVec 12) (checks : Nat → Nat → FetchChecks)
    (clean : flagView input.flags) (saved : input.location.savedPc ≠ -1)
    (address : input.previousPosition = input.location.linearPc.setWidth 32 - input.location.csBase.setWidth 32)
    (relative : input.location.pcRelative = true →
      input.location.storedEip.setWidth 32 = input.location.savedPc.setWidth 32 -
        input.location.csBase.setWidth 32) :
    cDirectionInstruction op input fetch subsequent offset checks =
      directionInstructionSpec op input fetch subsequent offset checks := by
  simp only [cDirectionInstruction, directionInstructionSpec, ia32SplitBeforeFetch_matches,
    fetchWidths_matches, leaFetchFault_matches, directionDecodeFault_matches,
    directionRetire_matches _ _ _ _ _ _ _ clean saved address relative]

end IA64.IA32Logic

namespace IA64.IA32Logic

def directionProductionInput (input : LeaInputs) (entry : LeaProductionEntry) : LeaInputs :=
  let shared := leaProductionInput input entry
  let next := cFlagAdvance input.prefixes shared.location.linearPc
  { shared with
    tb := { shared.tb with
      samePage := (cIa32SameTBPage (entry.firstPc.zeroExtend 64) next).getLsbD 0 } }

theorem directionProduction_matches (op : DirectionFlagOp) (input : LeaInputs)
    (entry : LeaProductionEntry) (fetch : LeaFetchState) (subsequent : Bool) (offset : BitVec 12)
    (checks : Nat → Nat → FetchChecks) (clean : flagView input.flags)
    (cflags : Ia32TBCflags entry.cflags) (widths : ∀ width ∈ entry.savedWidths, width ≤ 15)
    (count : entry.savedWidths.length ≤ 512) :
    cDirectionInstruction op (directionProductionInput input entry) fetch subsequent offset checks =
      directionInstructionSpec op (directionProductionInput input entry) fetch subsequent offset checks := by
  obtain ⟨absolute, saved, address⟩ := leaProductionEntryFacts input entry cflags widths count
  exact directionInstruction_matches _ _ _ _ _ _ clean saved address (by
    change (leaProductionInput input entry).location.pcRelative = true → _
    simp [absolute])

theorem flagControlWithDirectionPublication :
(∀ (context : FlagContext) (prefixes : List (BitVec 8)) (opcode : BitVec 8) (state : FlagState),
  context.ia32 = true → context.fetchAdmitted = true → context.psrDfh = false →
  flagLegacyPrefixes prefixes → prefixes.length < 15 → context.savedPc ≠ -1 →
  state.eip.toNat + prefixes.length + 1 < (if context.code32 then 2^32 else 2^16) →
  flagView state.flags → state.eip = context.linearPc.setWidth 32 - context.csBase.setWidth 32 →
  (context.pcRelative = true →
    context.storedEip.setWidth 32 = context.savedPc.setWidth 32 - context.csBase.setWidth 32) →
  cFlagRun context prefixes opcode state =
    sdmFlagRun (context.csBase.setWidth 32) prefixes.length opcode state) ∧
(∀ (op : DirectionFlagOp) (input : LeaInputs) (entry : LeaProductionEntry)
    (fetch : LeaFetchState) (subsequent : Bool) (offset : BitVec 12) (checks : Nat → Nat → FetchChecks),
    flagView input.flags → Ia32TBCflags entry.cflags →
    (∀ width ∈ entry.savedWidths, width ≤ 15) → entry.savedWidths.length ≤ 512 →
    cDirectionInstruction op (directionProductionInput input entry) fetch subsequent offset checks =
      directionInstructionSpec op (directionProductionInput input entry) fetch subsequent offset checks) ∧
(∀ (op : DirectionFlagOp) (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi)
    (site : Nat) (next : IA64GenericTail.Ref) (eip : List LeaEipOp) (ccDirty : Bool) (cc : BitVec 32),
    cDirectionPublication op host abi site next eip ccDirty cc =
      directionPublicationSpec op abi site next eip ccDirty cc) ∧
(∀ (op : DirectionFlagOp) (code32 : Bool) (prefixes : List (BitVec 8))
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat),
    (cDirectionDecodeFault op code32 prefixes).map (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (directionDecodeFaultSpec op code32 prefixes).map (fun (iim, code) => leaInterceptSpec abi site iim code)) := by
  refine ⟨flagControlFragment, directionProduction_matches, directionPublication_matches, ?_⟩
  intro op code32 prefixes host abi site
  simp only [directionDecodeFault_matches, leaInterceptPublication]

end IA64.IA32Logic
