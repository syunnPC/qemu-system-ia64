/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

structure LeaCompletion where
  linearIp : BitVec 32
  eflags : BitVec 32
  psr : BitVec 64
  breakpoints : BitVec 32
  debugCode : BitVec 32

private def cLeaComplete (location : FlagContext) (code32 : Bool)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (displacement flags hflags : BitVec 32)
    (psr : BitVec 64) (breakpoints : BitVec 32) : LeaCompletion :=
  let next := cLeaContinuation location code32 prefixes modrm sib displacement
  ⟨cCompleteIP location.csBase (next.zeroExtend 64), cCompleteEflags flags,
    cCompletePsr psr hflags, cCompleteBreakpointState, cCompleteDebug psr flags breakpoints⟩

private def leaCompleteSpec (base position : BitVec 32) (code32 : Bool)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (flags hflags : BitVec 32)
    (psr : BitVec 64) (breakpoints : BitVec 32) : LeaCompletion :=
  let address32 := code32 != prefixes.contains 0x67
  let next := sequentialEipSpec position prefixes (leaOperandBytesSpec address32 modrm sib)
  ⟨base + next, flags.extractLsb' 17 15 ++ 0#1 ++ flags.extractLsb' 0 16,
    psr.extractLsb' 38 26 ++ 0#1 ++ psr.extractLsb' 34 3 ++ hflags.extractLsb' 0 2 ++
      psr.extractLsb' 0 32, 0, completionDebug psr flags breakpoints⟩

theorem leaComplete_matches (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement flags hflags position : BitVec 32)
    (psr : BitVec 64) (breakpoints : BitVec 32)
    (legal : flagLegacyPrefixes prefixes) (saved : location.savedPc ≠ -1)
    (address : position = location.linearPc.setWidth 32 - location.csBase.setWidth 32)
    (relative : location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) :
    cLeaComplete location code32 prefixes modrm sib displacement flags hflags psr breakpoints =
      leaCompleteSpec (location.csBase.setWidth 32) position code32 prefixes modrm sib
        flags hflags psr breakpoints := by
  simp [cLeaComplete, leaCompleteSpec, leaContinuation_matches _ _ _ _ _ _ _ legal saved address relative,
    completeIP_matches, completeEflags_matches, completePsr_matches, completeDebug_matches,
    completeBreakpoints_matches]

structure LeaTBContext where
  flags : BitVec 32
  samePage : Bool
  opBufferFull : Bool
  exhausted : Bool
  directJumps : Bool

def leaTBEndSpec (context : LeaTBContext) : BitVec 8 :=
  if context.flags.getLsbD 8 || context.flags.getLsbD 3 then 1
  else if context.samePage && !context.opBufferFull && !context.exhausted then 0
  else 2

theorem leaTBEnd_matches (context : LeaTBContext) :
    cLeaTBEnd context.flags (if context.samePage then 1 else 0)
      (if context.opBufferFull then 1 else 0) (if context.exhausted then 1 else 0) =
        leaTBEndSpec context := by
  cases context
  dsimp only [cLeaTBEnd, leaTBEndSpec]
  bv_decide

def cLeaTBExit (location : FlagContext) (context : LeaTBContext) (next : BitVec 32) :
    Option (BitVec 32) :=
  let stop := cLeaTBEnd context.flags (if context.samePage then 1 else 0)
    (if context.opBufferFull then 1 else 0) (if context.exhausted then 1 else 0)
  if stop = 0 then none
  else if stop = 1 then some next
  else
    let needsMask := !location.pcRelative || !context.directJumps || !context.samePage
    some (cFlagExitEip location.code32 needsMask next)

def leaTBExitSpec (code32 : Bool) (context : LeaTBContext) (next : BitVec 32) :
    Option (BitVec 32) :=
  if leaTBEndSpec context = 0 then none
  else if code32 then some next
  else if leaTBEndSpec context = 1 then some next
  else some ((next.extractLsb' 0 16).zeroExtend 32)

theorem leaTBExit_matches (location : FlagContext) (context : LeaTBContext) (next : BitVec 32)
    (validDirect : location.pcRelative = true → context.directJumps = true →
      context.samePage = true → location.code32 = false → next < 0x10000) :
    cLeaTBExit location context next = leaTBExitSpec location.code32 context next := by
  simp only [cLeaTBExit, leaTBEnd_matches, leaTBExitSpec]
  by_cases continues : leaTBEndSpec context = 0
  · simp [continues]
  by_cases forced : leaTBEndSpec context = 1
  · simp [continues, forced]
  simp only [continues, forced, if_false, Option.some.injEq]
  cases codeSize : location.code32
  · simp only [Bool.false_eq_true, if_false, cFlagExitEip, cFlagExitMask]
    by_cases relative : location.pcRelative = true <;>
      by_cases direct : context.directJumps = true <;>
      by_cases same : context.samePage = true
    all_goals simp [relative, direct, same]
    all_goals bv_decide
  · simp [codeSize, cFlagExitEip, cFlagExitMask]
    bv_decide

end IA64.IA32Logic

namespace IA64.IA32Logic

structure LeaRetirement where
  gprs : BitVec 3 → BitVec 64
  completion : LeaCompletion
  exitEip : Option (BitVec 32)

def cLeaRetire (location : FlagContext) (tb : LeaTBContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement flags : BitVec 32) (psr : BitVec 64)
    (breakpoints : BitVec 32) (gprs : BitVec 3 → BitVec 64) : Option LeaRetirement :=
  if !location.ia32 || !location.fetchAdmitted || location.psrDfh then none
  else
    (cLeaSequence location.code32 prefixes 0x8d modrm sib displacement gprs).map fun nextRegs =>
      let completion :=
        cLeaComplete location location.code32 prefixes modrm sib displacement flags tb.flags psr breakpoints
      let next := cLeaContinuation location location.code32 prefixes modrm sib displacement
      ⟨nextRegs, completion, cLeaTBExit location tb next⟩

def leaRetireSpec (location : FlagContext) (tb : LeaTBContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement flags position : BitVec 32) (psr : BitVec 64)
    (breakpoints : BitVec 32) (gprs : BitVec 3 → BitVec 64) : Option LeaRetirement :=
  if location.ia32 && location.fetchAdmitted && !location.psrDfh then
    (leaSequenceSpec location.code32 prefixes 0x8d modrm sib displacement gprs).map fun nextRegs =>
      let code32 := location.code32
      let completion :=
        leaCompleteSpec (location.csBase.setWidth 32) position code32 prefixes modrm sib flags
          tb.flags psr breakpoints
      let width := leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib
      let next := sequentialEipSpec position prefixes width
      ⟨nextRegs, completion, leaTBExitSpec code32 tb next⟩
  else none

theorem leaRetireValue_matches (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement flags position : BitVec 32) (psr : BitVec 64) (breakpoints : BitVec 32)
    (gprs : BitVec 3 → BitVec 64) (legal : flagLegacyPrefixes prefixes)
    (saved : location.savedPc ≠ -1)
    (address : position = location.linearPc.setWidth 32 - location.csBase.setWidth 32)
    (relative : location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32)
    (validDirect : location.pcRelative = true → tb.directJumps = true →
      tb.samePage = true → location.code32 = false →
      sequentialEipSpec position prefixes
        (leaOperandBytesSpec (location.code32 != prefixes.contains 0x67) modrm sib) < 0x10000) :
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaRetireSpec location tb prefixes modrm sib displacement flags position psr breakpoints gprs := by
  unfold cLeaRetire leaRetireSpec
  rw [leaSequenceValue_matches _ _ _ _ _ _ _ legal]
  simp only [leaComplete_matches _ _ _ _ _ _ _ _ _ _ _ legal saved address relative,
    leaContinuation_matches _ _ _ _ _ _ _ legal saved address relative,
    leaTBExit_matches _ _ _ validDirect]
  cases location.ia32 <;> cases location.fetchAdmitted <;> cases location.psrDfh <;> rfl

theorem leaRetire_matches (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement flags position : BitVec 32) (psr : BitVec 64) (breakpoints : BitVec 32)
    (gprs : BitVec 3 → BitVec 64) (legal : flagLegacyPrefixes prefixes)
    (_sizeFits : prefixes.length + 7 ≤ 15) (saved : location.savedPc ≠ -1)
    (address : position = location.linearPc.setWidth 32 - location.csBase.setWidth 32)
    (relative : location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32)
    (validDirect : location.pcRelative = true → tb.directJumps = true →
      tb.samePage = true → location.code32 = false →
      sequentialEipSpec position prefixes
        (leaOperandBytesSpec (location.code32 != prefixes.contains 0x67) modrm sib) < 0x10000) :
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaRetireSpec location tb prefixes modrm sib displacement flags position psr breakpoints gprs :=
  leaRetireValue_matches _ _ _ _ _ _ _ _ _ _ _ legal saved address relative validDirect

end IA64.IA32Logic

namespace IA64.IA32Logic

def leaTBExitActualSpec (location : FlagContext) (context : LeaTBContext) (eip : BitVec 32) :
    Option (BitVec 32) :=
  if leaTBEndSpec context = 0 then none
  else if location.code32 || leaTBEndSpec context == 1 ||
      (location.pcRelative && context.directJumps && context.samePage) then some eip
  else some ((eip.extractLsb' 0 16).zeroExtend 32)

theorem leaTBExitActual_matches (location : FlagContext) (context : LeaTBContext) (eip : BitVec 32) :
    cLeaTBExit location context eip = leaTBExitActualSpec location context eip := by
  simp only [cLeaTBExit, leaTBEnd_matches, leaTBExitActualSpec]
  generalize leaTBEndSpec context = stop
  by_cases continues : stop = 0#8
  · simp [continues]
  by_cases forced : stop = 1#8
  · simp [continues, forced]
  cases size : location.code32 <;> cases relative : location.pcRelative <;>
    cases direct : context.directJumps <;> cases page : context.samePage <;>
    simp [size, relative, direct, page, continues, forced, beq_iff_eq, cFlagExitEip, cFlagExitMask, leaTBEndSpec] <;>
    bv_decide

-- Translation entry initializes pc_save from the IA-32 linear PC. The wider
-- sentinel is the result of committing an indirect target during a prior slot.
theorem ia32FreshSavedPc (linear : BitVec 32) :
    linear.zeroExtend 64 ≠ (0xffffffffffffffff : BitVec 64) := by
  bv_decide

end IA64.IA32Logic

namespace IA64.IA32Logic

def ia32FreshLocation (context : FlagContext) (base position : BitVec 32) : FlagContext :=
  let linear := (base + position).zeroExtend 64
  { context with
    linearPc := linear
    savedPc := linear
    storedEip := position.zeroExtend 64
    csBase := base.zeroExtend 64 }

theorem ia32FreshLocation_saved (context : FlagContext) (base position : BitVec 32) :
    (ia32FreshLocation context base position).savedPc ≠ -1 :=
  ia32FreshSavedPc _

theorem ia32FreshLocation_offset (context : FlagContext) (base position : BitVec 32) :
    position = (ia32FreshLocation context base position).linearPc.setWidth 32 -
      (ia32FreshLocation context base position).csBase.setWidth 32 := by
  dsimp only [ia32FreshLocation]
  bv_decide

theorem ia32FreshLocation_relative (context : FlagContext) (base position : BitVec 32) :
    (ia32FreshLocation context base position).storedEip.setWidth 32 =
      (ia32FreshLocation context base position).savedPc.setWidth 32 -
        (ia32FreshLocation context base position).csBase.setWidth 32 := by
  dsimp only [ia32FreshLocation]
  bv_decide

end IA64.IA32Logic

namespace IA64.IA32Logic

def leaDecodedRegistersSpec (location : FlagContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (disp : BitVec 32) (gprs : BitVec 3 → BitVec 64) :
    Option (BitVec 3 → BitVec 64) :=
  let scan := processPrefixes prefixStep prefixes 0
  let code32 := location.code32
  let address32 := code32 != scan.getLsbD 4
  let form := leaForm 0x8d modrm code32 (scan.getLsbD 3) (scan.getLsbD 2)
  leaWriteSpec gprs form address32 (addressParts modrm sib disp address32)

theorem leaDecodedRegisters_matches (location : FlagContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (disp : BitVec 32) (gprs : BitVec 3 → BitVec 64) :
    cLeaSequence location.code32 prefixes 0x8d modrm sib disp gprs =
      leaDecodedRegistersSpec location prefixes modrm sib disp gprs := by
  simp only [cLeaSequence, leaDecodedRegistersSpec, processPrefixes_matches, leaForm_matches,
    addressParts_matches, leaWrite_matches]

def leaDecodedContinuationSpec (location : FlagContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) : BitVec 32 :=
  let scan := processPrefixes prefixStep prefixes 0
  let count := leaOperandBytesSpec (location.code32 != scan.getLsbD 4) modrm sib
  let pc := location.linearPc + BitVec.ofNat 64 (prefixes.length + 1) + count.zeroExtend 64
  if location.savedPc = -1 then location.storedEip.setWidth 32
  else if location.pcRelative then
    location.storedEip.setWidth 32 + (pc.setWidth 32 - location.savedPc.setWidth 32)
  else pc.setWidth 32 - location.csBase.setWidth 32

theorem leaDecodedContinuation_matches (location : FlagContext) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (disp : BitVec 32) :
    cLeaContinuation location location.code32 prefixes modrm sib disp =
      leaDecodedContinuationSpec location prefixes modrm sib := by
  simp only [cLeaContinuation, leaDecodedContinuationSpec, cSequentialEip, processPrefixes_matches,
    addressParts_matches, leaOperandBytes_matches, flagAdvance_matches, relativeEip_matches,
    absoluteEip_matches]

def leaDecodedRetirementSpec (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (displacement flags : BitVec 32)
    (psr : BitVec 64) (breakpoints : BitVec 32) (gprs : BitVec 3 → BitVec 64) :
    Option LeaRetirement :=
  if location.ia32 && location.fetchAdmitted && !location.psrDfh then
    (leaDecodedRegistersSpec location prefixes modrm sib displacement gprs).map fun nextRegs =>
      let next := leaDecodedContinuationSpec location prefixes modrm sib
      let completion : LeaCompletion :=
        ⟨location.csBase.setWidth 32 + next,
          flags.extractLsb' 17 15 ++ 0#1 ++ flags.extractLsb' 0 16,
          psr.extractLsb' 38 26 ++ 0#1 ++ psr.extractLsb' 34 3 ++ tb.flags.extractLsb' 0 2 ++
            psr.extractLsb' 0 32, 0, completionDebug psr flags breakpoints⟩
      ⟨nextRegs, completion, leaTBExitActualSpec location tb next⟩
  else none

private theorem narrowZeroExtend (value : BitVec 32) :
    (value.zeroExtend 64).setWidth 32 = value := by
  bv_decide

theorem leaDecodedRetirement_matches (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (displacement flags : BitVec 32)
    (psr : BitVec 64) (breakpoints : BitVec 32) (gprs : BitVec 3 → BitVec 64) :
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaDecodedRetirementSpec location tb prefixes modrm sib displacement flags psr breakpoints gprs := by
  simp only [cLeaRetire, leaDecodedRetirementSpec, cLeaComplete, leaDecodedRegisters_matches,
    leaDecodedContinuation_matches, leaTBExitActual_matches, completeIP_matches, completeEflags_matches,
    completePsr_matches, completeBreakpoints_matches, completeDebug_matches, narrowZeroExtend]
  cases location.ia32 <;> cases location.fetchAdmitted <;> cases location.psrDfh <;> rfl

end IA64.IA32Logic
