/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

def flagControlOpcode (raw : BitVec 8) : BitVec 16 :=
  if raw = 0xf8 then 1 else if raw = 0xf9 then 2 else if raw = 0xf5 then 3
  else if raw = 0xfc then 4 else if raw = 0xfd then 5 else 0

theorem flagControlSelect_matches (raw : BitVec 8) (locked : Bool) :
    cFlagControlSelect raw (if locked then 1 else 0) =
      if flagControlOpcode raw = 0 then 0 else flagControlOpcode raw ||| (if locked then 0x100 else 0) := by
  dsimp only [cFlagControlSelect, flagControlOpcode]
  bv_decide

def prefixStep (byte bits segment : BitVec 8) : BitVec 32 :=
  let pack := fun (flags override : BitVec 8) => 0#15 ++ 1#1 ++ override ++ flags
  if byte = 0xf3 then pack ((bits &&& 0xfd) ||| 1) segment
  else if byte = 0xf2 then pack ((bits &&& 0xfe) ||| 2) segment
  else if byte = 0xf0 then pack (bits ||| 4) segment
  else if byte = 0x66 then pack (bits ||| 8) segment
  else if byte = 0x67 then pack (bits ||| 16) segment
  else if byte = 0x26 then pack bits 0
  else if byte = 0x2e then pack bits 1
  else if byte = 0x36 then pack bits 2
  else if byte = 0x3e then pack bits 3
  else if byte = 0x64 then pack bits 4
  else if byte = 0x65 then pack bits 5
  else 0#16 ++ segment ++ bits

theorem prefixStep_matches (byte bits segment : BitVec 8) :
    cPrefixStep byte bits segment = prefixStep byte bits segment := by
  dsimp only [cPrefixStep, prefixStep]
  bv_decide

def flagControlArithmetic (code : BitVec 16) (raw : BitVec 32) : BitVec 32 :=
  if code = 1 then cCLC raw else if code = 2 then cSTC raw else if code = 3 then cCMC raw else raw

def flagControlDirection (code : BitVec 16) (raw : BitVec 32) : BitVec 32 :=
  if code = 4 then cCLD else if code = 5 then cSTD else IA64.IA32Bridge.cFlagDirection raw

def flagControlEffect (code : BitVec 16) (raw : BitVec 32) : BitVec 32 :=
  let retired := raw &&& 0x003e7fd5
  let edited :=
    if code = 1 then retired &&& 0xfffffffe
    else if code = 2 then retired ||| 1
    else if code = 3 then retired ^^^ 1
    else if code = 4 then retired &&& 0xfffffbff
    else if code = 5 then retired ||| 0x400 else retired
  edited ||| 2

def cFlagControlMaterialized (code : BitVec 16) (raw : BitVec 32) : BitVec 32 :=
  IA64.IA32Bridge.cFlagRebuild (IA64.IA32Bridge.cFlagOrdinary raw)
    (flagControlArithmetic code (IA64.IA32Bridge.cFlagArithmetic raw)) (flagControlDirection code raw)

def cFlagControlRetire (code : BitVec 16) (raw : BitVec 32) : BitVec 32 :=
  cCompleteEflags (IA64.IA32Bridge.cFlagsLeave (cFlagControlMaterialized code raw))

theorem flagControlRetire_matches (code : BitVec 16) (raw : BitVec 32) :
    cFlagControlRetire code raw = flagControlEffect code raw := by
  rw [cFlagControlRetire, completeEflags_matches]
  dsimp only [cFlagControlMaterialized, flagControlArithmetic, flagControlDirection,
    cCLC, cSTC, cCMC, cCLD, cSTD,
    IA64.IA32Bridge.cFlagRebuild, IA64.IA32Bridge.cFlagOrdinary, IA64.IA32Bridge.cFlagArithmetic,
    IA64.IA32Bridge.cFlagDirection, IA64.IA32Bridge.cFlagsLeave, flagControlEffect]
  bv_decide

def processPrefixes (advance : BitVec 8 → BitVec 8 → BitVec 8 → BitVec 32)
    (bytes : List (BitVec 8)) (state : BitVec 32) : BitVec 32 :=
  bytes.foldl (fun current byte => advance byte (current.extractLsb' 0 8) (current.extractLsb' 8 8)) state

theorem processPrefixes_matches (bytes : List (BitVec 8)) (state : BitVec 32) :
    processPrefixes cPrefixStep bytes state = processPrefixes prefixStep bytes state := by
  have step : cPrefixStep = prefixStep := by
    funext byte bits segment
    exact prefixStep_matches byte bits segment
  rw [step]

#print axioms flagControlSelect_matches
#print axioms prefixStep_matches
#print axioms flagControlRetire_matches
#print axioms processPrefixes_matches

end IA64.IA32Logic

namespace IA64.IA32Logic

-- Non-repeat legacy override prefixes, considered only when admitted. The
-- byte-count bound also guarantees that the decoder does not probe byte 16.
def flagLegacyPrefix (byte : BitVec 8) : Prop :=
  byte = 0x26 ∨ byte = 0x2e ∨ byte = 0x36 ∨ byte = 0x3e ∨
  byte = 0x64 ∨ byte = 0x65 ∨ byte = 0x66 ∨ byte = 0x67

private def flagPrefixGroup (byte : BitVec 8) : Nat :=
  if byte = 0x66 then 1 else if byte = 0x67 then 2 else 0

def flagLegacyPrefixes (bytes : List (BitVec 8)) : Prop :=
  (∀ byte ∈ bytes, flagLegacyPrefix byte) ∧
    bytes.Pairwise (fun a b => flagPrefixGroup a ≠ flagPrefixGroup b)

private theorem prefixKeepsLock (byte bits seg : BitVec 8) (h : flagLegacyPrefix byte) :
    (cPrefixStep byte bits seg).getLsbD 2 = bits.getLsbD 2 ∧
    (cPrefixStep byte bits seg).getLsbD 16 = true := by
  rw [prefixStep_matches]
  dsimp only [flagLegacyPrefix, prefixStep] at *
  constructor <;> bv_decide

private theorem prefixSequenceKeepsLock (bytes : List (BitVec 8)) (input : BitVec 32)
    (legal : ∀ byte ∈ bytes, flagLegacyPrefix byte) :
    (processPrefixes cPrefixStep bytes input).getLsbD 2 = input.getLsbD 2 := by
  induction bytes generalizing input with
  | nil => rfl
  | cons byte rest ih =>
    have step := (prefixKeepsLock byte (input.extractLsb' 0 8) (input.extractLsb' 8 8)
      (legal byte (by simp))).1
    change (processPrefixes cPrefixStep rest
      (cPrefixStep byte (input.extractLsb' 0 8) (input.extractLsb' 8 8))).getLsbD 2 = _
    rw [ih _ (fun b member => legal b (by simp [member])), step]
    bv_decide

private theorem flagOpcodeTerminatesScan (opcode : BitVec 8) (entry : flagControlOpcode opcode ≠ 0)
    (bits seg : BitVec 8) : (cPrefixStep opcode bits seg).getLsbD 16 = false := by
  rw [prefixStep_matches]
  dsimp only [prefixStep, flagControlOpcode] at *
  bv_decide

def cFlagAdvance (prefixes : List (BitVec 8)) (pc : BitVec 64) : BitVec 64 :=
  cFlagNextPc (prefixes.foldl (fun cursor _ => cFlagNextPc cursor) pc)

private theorem flagAdvance_matches (prefixes : List (BitVec 8)) (pc : BitVec 64) :
    cFlagAdvance prefixes pc = pc + BitVec.ofNat 64 (prefixes.length + 1) := by
  have byte (a : BitVec 64) : cFlagNextPc a = a + 1 := by
    dsimp only [cFlagNextPc]
    bv_decide
  induction prefixes generalizing pc with
  | nil => exact byte _
  | cons head rest ih =>
    change cFlagAdvance rest (cFlagNextPc pc) = _
    have length : (head :: rest).length + 1 = 1 + (rest.length + 1) := by
      simp only [List.length_cons]
      omega
    rw [ih, byte, BitVec.add_assoc, length]
    simp only [BitVec.ofNat_add]
    rfl

structure FlagState where
  eip : BitVec 32
  flags : BitVec 32
  gprs : BitVec 3 → BitVec 32
  memory : BitVec 64 → BitVec 8

structure FlagContext where
  ia32 : Bool
  fetchAdmitted : Bool
  psrDfh : Bool
  code32 : Bool
  linearPc : BitVec 64
  savedPc : BitVec 64
  storedEip : BitVec 64
  csBase : BitVec 64
  pcRelative : Bool

structure FlagCompletion where
  state : FlagState
  nextLinear : BitVec 32

def cFlagRun (context : FlagContext) (prefixes : List (BitVec 8)) (opcode : BitVec 8)
    (state : FlagState) : Option FlagCompletion :=
  let scan := processPrefixes cPrefixStep prefixes 0xff00
  let decode := cFlagControlSelect opcode (if scan.getLsbD 2 then 1 else 0)
  if !context.ia32 || !context.fetchAdmitted || context.psrDfh then none
  else if 15 ≤ prefixes.length ∨ context.savedPc = -1 ∨ decode = 0 ∨ decode.getLsbD 8 ∨
      (cPrefixStep opcode (scan.extractLsb' 0 8) (scan.extractLsb' 8 8)).getLsbD 16 then none
  else
    let pc := cFlagAdvance prefixes context.linearPc
    let nextEip :=
      if context.pcRelative then (cRelativeEip pc context.savedPc context.storedEip).setWidth 32
      else cAbsoluteEip pc context.csBase
    some ⟨{state with eip := nextEip, flags := cFlagControlRetire decode state.flags},
      cCompleteIP context.csBase (nextEip.setWidth 64)⟩

-- SDM Vol. 4 pp. 4:59, 4:60, 4:64, 4:371, 4:372. The flag-only
-- instruction does not designate any GPR or data-memory operand.
private def flagOperation (opcode : BitVec 8) : BitVec 16 :=
  if opcode = 0xf8 then 1 else if opcode = 0xf9 then 2 else if opcode = 0xf5 then 3
  else if opcode = 0xfc then 4 else if opcode = 0xfd then 5 else 0

-- Retiring a regular instruction clears RF independently of its flag edit.
def sdmFlagResult (opcode : BitVec 8) (flags : BitVec 32) : BitVec 32 :=
  let noRf := flags.extractLsb' 17 15 ++ 0#1 ++ flags.extractLsb' 0 16
  if opcode = 0xf8 then noRf.extractLsb' 1 31 ++ 0#1
  else if opcode = 0xf9 then noRf.extractLsb' 1 31 ++ 1#1
  else if opcode = 0xf5 then noRf.extractLsb' 1 31 ++ ~~~(noRf.extractLsb' 0 1)
  else if opcode = 0xfc then noRf.extractLsb' 11 21 ++ 0#1 ++ noRf.extractLsb' 0 10
  else if opcode = 0xfd then noRf.extractLsb' 11 21 ++ 1#1 ++ noRf.extractLsb' 0 10
  else noRf

def sdmFlagRun (csBase : BitVec 32) (prefixLength : Nat) (opcode : BitVec 8)
    (state : FlagState) : Option FlagCompletion :=
  if flagOperation opcode = 0 then none
  else
    let nextEip := state.eip + BitVec.ofNat 32 (prefixLength + 1)
    some ⟨{state with eip := nextEip, flags := sdmFlagResult opcode state.flags}, csBase + nextEip⟩

def flagView (raw : BitVec 32) : Prop :=
  raw &&& 0x003f7fd7 = raw ∧ raw.getLsbD 1 = true

private theorem sdmFlagResult_matches (op : BitVec 8) (flags : BitVec 32) (clean : flagView flags) :
    cFlagControlRetire (flagControlOpcode op) flags = sdmFlagResult op flags := by
  rw [flagControlRetire_matches]
  obtain ⟨mask, bit⟩ := clean
  dsimp only [sdmFlagResult, flagControlEffect, flagControlOpcode]
  bv_decide

-- The call carries the next EIP. Sequential TB exit publishes the same
-- continuation. Fetch/debug/high-FP admission is upstream of this step.
theorem flagControlFragment (context : FlagContext) (prefixes : List (BitVec 8))
    (opcode : BitVec 8) (state : FlagState)
    (mode : context.ia32 = true) (fetch : context.fetchAdmitted = true)
    (highFp : context.psrDfh = false)
    (legal : flagLegacyPrefixes prefixes)
    (size : prefixes.length < 15)
    (saved : context.savedPc ≠ -1)
    (_offsetFits : state.eip.toNat + prefixes.length + 1 <
      (if context.code32 then 2^32 else 2^16))
    (clean : flagView state.flags)
    (position : state.eip = context.linearPc.setWidth 32 - context.csBase.setWidth 32)
    (relative : context.pcRelative = true →
      context.storedEip.setWidth 32 = context.savedPc.setWidth 32 - context.csBase.setWidth 32) :
    cFlagRun context prefixes opcode state =
      sdmFlagRun (context.csBase.setWidth 32) prefixes.length opcode state := by
  unfold cFlagRun sdmFlagRun
  -- The scoped next offset is representable in the current legacy code size.
  have unlocked : (processPrefixes cPrefixStep prefixes 0xff00).getLsbD 2 = false :=
    (prefixSequenceKeepsLock _ _ legal.1).trans (by decide)
  have selection : cFlagControlSelect opcode 0 = flagControlOpcode opcode := by
    have selected := flagControlSelect_matches opcode false
    change cFlagControlSelect opcode 0 =
      (if flagControlOpcode opcode = 0 then 0 else flagControlOpcode opcode ||| 0) at selected
    rw [selected]
    split <;> simp_all
  simp only [unlocked, if_false, Bool.false_eq_true, Nat.not_le_of_gt size, saved, false_or, selection,
    mode, fetch, highFp, Bool.not_true, Bool.false_or]
  change (if _ then _ else _) =
    (if flagControlOpcode opcode = 0 then _ else _)
  by_cases code : flagControlOpcode opcode = 0
  · simp [code]
  have lockbit : (flagControlOpcode opcode).getLsbD 8 = false := by
    dsimp only [flagControlOpcode]
    bv_decide
  simp only [code, lockbit, flagOpcodeTerminatesScan _ code, Bool.false_eq_true, or_false, if_false]
  have next : (if context.pcRelative then
      (cRelativeEip (cFlagAdvance prefixes context.linearPc) context.savedPc context.storedEip).setWidth 32
    else cAbsoluteEip (cFlagAdvance prefixes context.linearPc) context.csBase) =
      state.eip + BitVec.ofNat 32 (prefixes.length + 1) := by
    rw [flagAdvance_matches]
    by_cases rel : context.pcRelative = true
    · simp only [if_pos rel, relativeEip_matches]
      have h := relative rel
      generalize prefixes.length + 1 = length
      have count : (BitVec.ofNat 64 length).setWidth 32 = BitVec.ofNat 32 length := by
        exact BitVec.setWidth_ofNat_of_le (by decide) _
      rw [← count]
      bv_decide
    · simp only [if_neg rel, absoluteEip_matches]
      generalize prefixes.length + 1 = length
      have count : (BitVec.ofNat 64 length).setWidth 32 = BitVec.ofNat 32 length := by
        exact BitVec.setWidth_ofNat_of_le (by decide) _
      rw [← count]
      bv_decide
  rw [next, sdmFlagResult_matches _ _ clean, completeIP_matches]
  simp

-- Normal sequential block exit may narrow the computed continuation by
-- CS.D. Near the code-size boundary the mask is observable.
def cFlagExitEip (code32 applyMask : Bool) (next : BitVec 32) : BitVec 32 :=
  if applyMask then next &&& cFlagExitMask (if code32 then 1 else 0) else next

theorem flagControlExit_matches (code32 applyMask : Bool) (next : BitVec 32)
    (fits : code32 = false → next < 0x10000) :
    cFlagExitEip code32 applyMask next = next := by
  cases code32 <;> cases applyMask <;> simp only [cFlagExitEip, cFlagExitMask,
    Bool.false_eq_true, if_false, if_true] <;> try rfl
  · have small := fits rfl
    bv_decide
  · bv_decide

theorem flagControlExitWithinCodeSize
    (code32 applyMask : Bool) (eip : BitVec 32) (prefixLength : Nat)
    (fits : eip.toNat + prefixLength + 1 < (if code32 then 2^32 else 2^16)) :
    let continuation := eip + BitVec.ofNat 32 (prefixLength + 1)
    cFlagExitEip code32 applyMask continuation = continuation := by
  dsimp only
  apply flagControlExit_matches
  intro code16
  simp only [code16, Bool.false_eq_true, if_false] at fits
  have lenFits : prefixLength + 1 < 2^32 := by omega
  have sumFits : eip.toNat + (prefixLength + 1) < 2^32 := by omega
  change (eip + BitVec.ofNat 32 (prefixLength + 1)).toNat < 65536
  rw [BitVec.toNat_add, BitVec.toNat_ofNat, Nat.mod_eq_of_lt lenFits, Nat.mod_eq_of_lt sumFits]
  omega

-- The materialized TF bit used by the completion helper is independent of
-- CF, DF and the automatic per-instruction clearing of RF (SDM Vol. 2 Table 10-3).
theorem flagControlDebug_matches (opcode : BitVec 8) (psr : BitVec 64)
    (flags breakpoints : BitVec 32) :
    cCompleteDebug psr (cFlagControlMaterialized (flagControlOpcode opcode) flags) breakpoints =
      completionDebug psr flags breakpoints := by
  rw [completeDebug_matches]
  have tf : (cFlagControlMaterialized (flagControlOpcode opcode) flags).getLsbD 8 =
      flags.getLsbD 8 := by
    dsimp only [cFlagControlMaterialized, flagControlArithmetic, flagControlDirection,
      cCLC, cSTC, cCMC, cCLD, cSTD, IA64.IA32Bridge.cFlagRebuild,
      IA64.IA32Bridge.cFlagOrdinary, IA64.IA32Bridge.cFlagArithmetic, IA64.IA32Bridge.cFlagDirection]
    bv_decide
  simp only [completionDebug, tf]

-- F0's #UD is an Instruction Intercept on this IA-64 system
-- (SDM Vol. 4 pp. 4:272–273 and Vol. 2 p. 2:220).
def cFlagLockRequest (data32 address32 : Bool) (opcode : BitVec 8) :
    Option (BitVec 64 × BitVec 32) :=
  let scan := cPrefixStep 0xf0 0 0xff
  let tag := cFlagControlSelect opcode (if scan.getLsbD 2 then 1 else 0)
  if tag.getLsbD 8 then
    some (cIllegalIim (opcode.setWidth 64) 1,
      cIllegalCode 1 (if data32 then 1 else 0) (if address32 then 1 else 0)
        (scan.extractLsb' 0 3) (scan.extractLsb' 8 8))
  else none

theorem flagControlLock_matches (data32 address32 : Bool) (opcode : BitVec 8) :
    cFlagLockRequest data32 address32 opcode =
      if flagControlOpcode opcode = 0 then none
      else some (opcode.setWidth 64, 0x1008 |||
        (if data32 then 2 else 0) ||| (if address32 then 4 else 0)) := by
  have scan : cPrefixStep 0xf0 0 0xff = 0x1ff04 := by decide
  unfold cFlagLockRequest
  rw [scan]
  change (if (cFlagControlSelect opcode 1).getLsbD 8 then
      some (cIllegalIim (opcode.setWidth 64) 1,
        cIllegalCode 1 (if data32 then 1 else 0) (if address32 then 1 else 0) 4 255)
    else none) = _
  have selected := flagControlSelect_matches opcode true
  change cFlagControlSelect opcode 1 =
    (if flagControlOpcode opcode = 0 then 0 else flagControlOpcode opcode ||| 0x100) at selected
  rw [selected]
  by_cases form : flagControlOpcode opcode = 0
  · simp [form]
  have locked : (flagControlOpcode opcode ||| 0x100).getLsbD 8 = true := by
    bv_decide
  simp only [if_neg form, locked, if_true]
  rw [illegalIim_matches,
    illegalCode_matches 1 data32 address32 4 255 (Or.inl (by decide))]
  have iim : opcodeIim (opcode.setWidth 64) 1 = opcode.setWidth 64 := by
    dsimp only [opcodeIim]
    bv_decide
  have code : illegalCode 1 data32 address32 4 255 =
      0x1008 ||| (if data32 then 2 else 0) ||| (if address32 then 4 else 0) := by
    cases data32 <;> cases address32 <;> decide
  rw [iim, code]

#print axioms flagControlExit_matches
#print axioms flagControlExitWithinCodeSize
#print axioms flagControlDebug_matches
#print axioms flagControlLock_matches

end IA64.IA32Logic
