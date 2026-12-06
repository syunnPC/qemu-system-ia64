/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.AlatLoadPublication

open ScalarPublication
open IA64GenericTail (Abi Operand Operation)
open IA64HelperEmitters (Host Metadata)

inductive Mode where
  | advanced | clear | retain
  deriving DecidableEq

inductive Call where
  | lookup | begin | allowed | alloc | remove
  deriving DecidableEq

inductive Label where
  | hit | unsupported | finish | allocation
  deriving DecidableEq

inductive Op where
  | localOp (op : LoadOp)
  | call (op : Operation)
  | brcond (onNonzero : Bool) (result : Call) (target : Label)
  | branch (target : Label)
  | label (target : Label)
  deriving DecidableEq

def locals (ops : List LoadOp) : List Op := ops.map .localOp

def addr : Operand := ⟨.i64, .memoryAddress 0⟩
def env : Operand := ⟨.ptr, .env⟩
def arg (value : Nat) : Operand := ⟨.i32, .i32 (BitVec.ofNat 32 value)⟩

def result (k : Call) : Operand :=
  ⟨.i64, .atomicOperand (match k with | .lookup => 8 | .begin => 9 | _ => 10)⟩

def args (l : Load) (m : Mode) : Call → List Operand
  | .lookup => [env, arg l.target.val, addr, arg l.width.bytes, arg (if m = .clear then 1 else 0)]
  | .begin => [env]
  | .allowed => [env, addr]
  | .alloc => [env, arg l.target.val, addr, arg l.width.bytes, result .begin]
  | .remove => [env, arg l.target.val]

def outputs : Call → List Operand
  | .lookup => [result .lookup]
  | .begin => [result .begin]
  | .allowed => [result .allowed]
  | _ => []

def sourceMeta (host : Host) : Call → Metadata
  | .lookup => (IA64HelperEmitters.compiled_check_load_alat_addr host).metadata
  | .begin => (IA64HelperEmitters.compiled_alat_load_begin host).metadata
  | .allowed => (IA64HelperEmitters.compiled_advanced_load_allowed host).metadata
  | .alloc => (IA64HelperEmitters.compiled_set_alat host).metadata
  | .remove => (IA64HelperEmitters.compiled_invalidate_alat_reg host).metadata

def descriptor (k : Call) : IA64HelperEmitters.Declaration :=
  match k with
  | .lookup => ⟨"check_load_alat_addr", .i64, [.env, .i32, .i64, .i32, .i32], 2⟩
  | .begin => ⟨"alat_load_begin", .i64, [.env], 1⟩
  | .allowed => ⟨"advanced_load_allowed", .i64, [.env, .i64], 2⟩
  | .alloc => ⟨"set_alat", .noResult, [.env, .i32, .i64, .i32, .i64], 2⟩
  | .remove => ⟨"invalidate_alat_reg", .noResult, [.env, .i32], 1⟩

theorem metaMatches (host : Host) (k : Call) :
    sourceMeta host k = IA64HelperEmitters.expectedMetadata (descriptor k) := by
  cases host <;> cases k <;> decide

def cCall (host : Host) (abi : Abi) (site : Nat) (l : Load) (m : Mode) (k : Call) : List Op :=
  (IA64GenericTail.cAppendCall abi site (outputs k) (args l m k) (sourceMeta host k)).map .call

def callIR (abi : Abi) (site : Nat) (l : Load) (m : Mode) (k : Call) : List Op :=
  (IA64GenericTail.appendCall abi site (outputs k) (args l m k)
    (IA64HelperEmitters.expectedMetadata (descriptor k))).map .call

theorem callMatches (host : Host) (abi : Abi) (site : Nat) (l : Load) (m : Mode) (k : Call) :
    cCall host abi site l m k = callIR abi site l m k := by
  simp only [cCall, callIR, metaMatches, IA64GenericTail.callPublication]

def issueBody (call : Nat → Call → List Op) (m : Mode) (full : Bool)
    (checkAlign access clearTarget failTarget afterAcquire : List Op) : List Op :=
  match m with
  | .advanced =>
    checkAlign ++ call 0 .allowed ++ [.brcond false .allowed .unsupported] ++
    (if full then call 1 .begin else []) ++ access ++ clearTarget ++
    (if full then call 2 .alloc else []) ++ [.branch .finish, .label .unsupported] ++
    (if full then call 3 .remove else []) ++ failTarget ++ [.label .finish]
  | .clear | .retain =>
    let lookup := if full then call 0 .lookup ++ [.brcond true .lookup .hit] else []
    let allocate := full && m == .retain
    lookup ++ checkAlign ++ (if allocate then call 1 .begin else []) ++ access ++ clearTarget ++
      (if allocate then call 2 .allowed ++ [.brcond false .allowed .allocation] ++
        call 3 .alloc ++ [.label .allocation] else []) ++
      (if full then [.label .hit] else []) ++ afterAcquire

def wrote (l : Load) (o : LoadOptions) : List Op :=
  locals (clearNat o l.target (afterBaseCheck o l l.target))

def failed (l : Load) (o : LoadOptions) : List Op :=
  .localOp (.mov (.gr l.target) (.imm 0)) :: wrote l o

def cEntered (host : Host) (abi : Abi) (site : Nat) (p : Position) (m : Mode)
    (l : Load) (o : LoadOptions) : List Op :=
  locals (snapshots o l) ++
  if l.target = 0 then locals (writeback o l (o.knownNaT l.base)) else
    let n := o.native
    let guards := cDataDebug host abi (site + 1) p l.width o.debug ++
      cAlignment host abi (site + 2) p l.width o.extractNaturalMask
    let access := decodeProbe l.target (cProbe host abi (site + 3) n.virtualAddress n.merced l.width n.caps) ++
      memOps l.target (qemuLd l.width o.plumbing)
    locals (cNatCheck host abi site p l.base (o.knownNaT l.base)) ++
      issueBody (fun step => cCall host abi (site + 4 + step) l m) m n.fullAlat
        (locals guards) (locals access) (wrote l o) (failed l o)
        (locals (memOps l.target (explicitMB (if l.acquire then 0x15 else 0)))) ++
      locals (writeback o l (afterBaseCheck o l l.base))

def enteredIR (abi : Abi) (site : Nat) (p : Position) (m : Mode) (l : Load)
    (o : LoadOptions) : List Op :=
  locals (snapshots o l) ++
  if l.target = 0 then locals (writeback o l (o.knownNaT l.base)) else
    let n := o.native
    let guards := dataDebug abi (site + 1) p l.width o.debug ++
      alignment abi (site + 2) p l.width o.extractNaturalMask
    let access := decodeProbe l.target (expectedProbe abi (site + 3) n.virtualAddress n.merced l.width n.caps) ++
      memOps l.target (scalarPlan true l.width o.plumbing)
    locals (natCheck abi site p l.base (o.knownNaT l.base)) ++
      issueBody (fun step => callIR abi (site + 4 + step) l m) m n.fullAlat
        (locals guards) (locals access) (wrote l o) (failed l o)
        (locals (memOps l.target (explicitMB (if l.acquire then 0x15 else 0)))) ++
      locals (writeback o l (afterBaseCheck o l l.base))

theorem enteredMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (m : Mode)
    (l : Load) (o : LoadOptions) :
    cEntered host abi site p m l o = enteredIR abi site p m l o := by
  simp only [cEntered, enteredIR, dataDebugMatches, alignmentMatches, natCheckMatches,
    probePublication, (genericPublication l.width o.plumbing).1]
  have calls : (fun step => cCall host abi (site + 4 + step) l m) =
      (fun step => callIR abi (site + 4 + step) l m) := by
    funext step k
    exact callMatches _ _ _ _ _ _
  rw [calls]

end TcgMemory.AlatLoadPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation
open AlatLoadPublication (Mode)

inductive AlatOpcode where
  | ld1a | ld2a | ld4a | ld8a
  | ld1cClr | ld2cClr | ld4cClr | ld8cClr
  | ld1cNc | ld2cNc | ld4cNc | ld8cNc

def AlatOpcode.mode : AlatOpcode → Mode
  | .ld1a | .ld2a | .ld4a | .ld8a => .advanced
  | .ld1cClr | .ld2cClr | .ld4cClr | .ld8cClr => .clear
  | .ld1cNc | .ld2cNc | .ld4cNc | .ld8cNc => .retain

def AlatOpcode.width : AlatOpcode → Width
  | .ld1a | .ld1cClr | .ld1cNc => .w1
  | .ld2a | .ld2cClr | .ld2cNc => .w2
  | .ld4a | .ld4cClr | .ld4cNc => .w4
  | .ld8a | .ld8cClr | .ld8cNc => .w8

def AlatOpcode.acquire : AlatOpcode → Option (BitVec 6)
  | .ld1cClr => some 40
  | .ld2cClr => some 41
  | .ld4cClr => some 42
  | .ld8cClr => some 43
  | _ => none

def AlatOpcode.form (k : AlatOpcode) : Form :=
  let row : BitVec 6 := match k.mode with | .advanced => 8 | .clear => 32 | .retain => 36
  .load (row + sizeCode k.width) none k.acquire

def alatWire : AlatOpcode → Word → Word → Word → BitVec 2 → Observation
  | .ld1a => bundleLD1A
  | .ld2a => bundleLD2A
  | .ld4a => bundleLD4A
  | .ld8a => bundleLD8A
  | .ld1cClr => bundleLD1C_CLR
  | .ld2cClr => bundleLD2C_CLR
  | .ld4cClr => bundleLD4C_CLR
  | .ld8cClr => bundleLD8C_CLR
  | .ld1cNc => bundleLD1C_NC
  | .ld2cNc => bundleLD2C_NC
  | .ld4cNc => bundleLD4C_NC
  | .ld8cNc => bundleLD8C_NC

theorem alatDecoder (k : AlatOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit k.form (alatWire k) := by
  cases k
  case ld1a => exact LD1A_complete
  case ld2a => exact LD2A_complete
  case ld4a => exact LD4A_complete
  case ld8a => exact LD8A_complete
  case ld1cClr => exact LD1C_CLR_complete
  case ld2cClr => exact LD2C_CLR_complete
  case ld4cClr => exact LD4C_CLR_complete
  case ld8cClr => exact LD8C_CLR_complete
  case ld1cNc => exact LD1C_NC_complete
  case ld2cNc => exact LD2C_NC_complete
  case ld4cNc => exact LD4C_NC_complete
  case ld8cNc => exact LD8C_NC_complete

def legalAlat (k : AlatOpcode) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit k.form s.low s.high s.index

def recordLoadVariant (w : Width) (wire : Observation) : Load :=
  let f := recordFields wire
  ⟨predValue f.qp, regValue f.r1, regValue f.r3, w, f.acquire, recordUpdate wire⟩

def expectedLoadVariant (w : Width) (acquireCode : Option (BitVec 6)) (r : Slot) : Load :=
  let update := if r.extractLsb' 37 4 == 4 && r.getLsbD 36 then .register (regValue (r.extractLsb' 13 7))
                else if r.extractLsb' 37 4 == 5 then .immediate (sdIncrement .ld1 r)
                else .none
  let x6 := r.extractLsb' 30 6
  let acquire := acquireCode.isSome && acquireCode.getD 0 == x6
  ⟨predValue (r.extractLsb' 0 6), regValue (r.extractLsb' 6 7), regValue (r.extractLsb' 20 7),
    w, acquire, update⟩

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem loadVariantRecord (w : Width) (mode : BitVec 6) (acquireCode : Option (BitVec 6))
    (r : Slot) (ip : Word) (index : BitVec 8) :
    recordLoadVariant w (aRecord (.load mode none acquireCode) mUnit r ip index) =
      expectedLoadVariant w acquireCode r := by
  have ⟨q, dest, src, base⟩ := loadFields r mode none acquireCode
  have flags (acquire : Option (BitVec 6)) :
      let tail := aRecordTail (.load mode none acquire) r
      tail.getLsbD 16 = (r.extractLsb' 37 4 == 4 && r.getLsbD 36) ∧
      tail.getLsbD 15 = (r.extractLsb' 37 4 == 5) ∧
      tail.getLsbD 14 = (acquire.isSome && acquire.getD 0 == r.extractLsb' 30 6) := by
    simp only [aRecordTail, updateByRegister, updateByImmediate, memAcquire, BitVec.getLsbD_append]
    cases acquire <;> simp [hasExtension, Option.isSome, Option.getD] <;> bv_decide
  obtain ⟨reg, imm, acq⟩ := flags acquireCode
  have target : (aR1 (.load mode none acquireCode) r).extractLsb' 0 7 = r.extractLsb' 6 7 := dest
  unfold recordLoadVariant expectedLoadVariant
  rw [recordProjection]
  rw [q, target, base, acq]
  unfold recordUpdate
  rw [recordLowBit _ _ _ _ 16 (by decide), recordLowBit _ _ _ _ 15 (by decide), reg, imm]
  by_cases ru : (r.extractLsb' 37 4 == 4 && r.getLsbD 36) = true
  · have both : (r.extractLsb' 37 4 == 4) = true ∧ r.getLsbD 36 = true := by
      simpa only [Bool.and_eq_true] using ru
    have major : r.extractLsb' 37 4 = 4 := beq_iff_eq.mp both.1
    have rf := congrArg DecodedFields.r2 (recordProjection (.load mode none acquireCode) r ip index)
    change (aRecord (.load mode none acquireCode) mUnit r ip index).extractLsb' 202 7 =
      (aR2 (.load mode none acquireCode) r).extractLsb' 0 7 at rf
    rw [if_pos ru, if_pos ru, rf, src]
    simp only [operandR2, Bool.false_eq_true, if_false, major, if_true, ru]
  · rw [if_neg ru, if_neg ru]
    by_cases iu : (r.extractLsb' 37 4 == 5) = true
    · have addend := loadTailImmediate r mode none acquireCode
      have major := beq_iff_eq.mp iu
      rw [if_pos iu, if_pos iu, recordImmediate, addend]
      simp only [aImm, major, if_true, imm9, sdIncrement, isStore, Bool.false_eq_true, if_false]
    · rw [if_neg iu, if_neg iu]

def recordAlat (k : AlatOpcode) := recordLoadVariant k.width

def expectedAlat (k : AlatOpcode) := expectedLoadVariant k.width k.acquire


set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem alatSelected (k : AlatOpcode) (s : SlotInput) (legal : legalAlat k s) :
    let wire := alatWire k s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ recordAlat k wire = expectedAlat k (raw s) := by
  dsimp
  have bound := alatDecoder k s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := by cases k <;> exact u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  exact loadVariantRecord _ _ _ _ _ _

end TcgMemory.Encoded

namespace TcgMemory.AlatLoadPublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

def qualifyLoad {Output : Type} (wrap : LoadOp → Output) (l : Load) (known : Option Bool) (dest base : List LoadOp) (exception body : List Output) :
    Bool × List Output :=
  if known = some false then (true, [])
  else
    let dynamic := hasDynamicPredicate l.qp known
    let overlap := updated l.update && l.target == l.base
    let introOps := if dynamic then [wrap (.brcondEq (.predicate l.qp) (.imm 0) .predicate)] else []
    (dynamic || !overlap, introOps ++ (dest ++ base).map wrap ++
      (if overlap then exception else body) ++
      (if dynamic then [wrap (.label .predicate)] else []))

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (m : Mode)
    (l : Load) (o : LoadOptions) (cache : FrameCache) : Bool × List Op :=
  let commit := o.knownPredicate == some true
  let (dest, cache) := cFrame host abi site p l.target .frameDest commit cache
  let base := if updated l.update then (cFrame host abi (site + 1) p l.base .frameBase commit cache).1 else []
  qualifyLoad Op.localOp l o.knownPredicate dest base (locals (cIllegal host abi (site + 2) p))
    (cEntered host abi (site + 3) p m l o)

def issueIR (abi : Abi) (site : Nat) (p : Position) (m : Mode)
    (l : Load) (o : LoadOptions) (cache : FrameCache) : Bool × List Op :=
  let commit := o.knownPredicate == some true
  let (dest, cache) := frame abi site p l.target .frameDest commit cache
  let base := if updated l.update then (frame abi (site + 1) p l.base .frameBase commit cache).1 else []
  qualifyLoad Op.localOp l o.knownPredicate dest base (locals (illegal abi (site + 2) p))
    (enteredIR abi (site + 3) p m l o)

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (m : Mode)
    (l : Load) (o : LoadOptions) (cache : FrameCache) :
    cIssue host abi site p m l o cache = issueIR abi site p m l o cache := by
  simp only [cIssue, issueIR, frameMatches, illegalMatches, enteredMatches]

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | operation (op : Op)
  deriving DecidableEq

def options (s : Encoded.SlotInput) (c : IA64Add.Context) (z o : Word) (opts : LoadOptions) : LoadOptions :=
  let loaded := loadControls s c z o opts
  {loaded with plumbing := {loaded.plumbing with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}}

def cAlatSlot (host : Host) (abi : Abi) (site : Nat) (k : Encoded.AlatOpcode) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : Option (List SlotOp) :=
  let wire := Encoded.alatWire k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let l := Encoded.recordAlat k wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) k.mode l (options s c z o opts) cache
    let post := if body.1 then IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext else []
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.2.map .operation ++
      post.map .control)
  else none

def alatSlot (abi : Abi) (site : Nat) (k : Encoded.AlatOpcode) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : List SlotOp :=
  let l := Encoded.expectedAlat k (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) k.mode l (options s c z o opts) cache
  let post := if body.1 then IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext else []
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.2.map .operation ++
    post.map .control

theorem wholeAlat (k : Encoded.AlatOpcode) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word)
    (legal : Encoded.legalAlat k s) :
    cAlatSlot host abi site k s state ctx ri z o opts cache tb pcNext =
      some (alatSlot abi site k s state ctx ri z o opts cache tb pcNext) := by
  obtain ⟨selected, load⟩ := Encoded.alatSelected k s legal
  have stop := IA64Add.emittedStop_matches (FullDecodeSpec.templateBits s.low) s.index legal.1
  have context : lookupContext s ctx ri true = lookupContext s ctx ri false := by
    simp [lookupContext, stop]
  have rt : ∀ value, (lookupContext s ctx ri false).knownRI = some value → value < 256#64 := by
    cases ri with
    | none => simp [lookupContext]
    | some x =>
      intro value fact
      have hx := Option.some.inj fact
      rw [← hx]
      bv_decide
  simp only [cAlatSlot, alatSlot, selected, if_true, load, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev ld1aPublication := wholeAlat .ld1a
abbrev ld2aPublication := wholeAlat .ld2a
abbrev ld4aPublication := wholeAlat .ld4a
abbrev ld8aPublication := wholeAlat .ld8a
abbrev ld1cClrPublication := wholeAlat .ld1cClr
abbrev ld2cClrPublication := wholeAlat .ld2cClr
abbrev ld4cClrPublication := wholeAlat .ld4cClr
abbrev ld8cClrPublication := wholeAlat .ld8cClr
abbrev ld1cNcPublication := wholeAlat .ld1cNc
abbrev ld2cNcPublication := wholeAlat .ld2cNc
abbrev ld4cNcPublication := wholeAlat .ld4cNc
abbrev ld8cNcPublication := wholeAlat .ld8cNc

end TcgMemory.AlatLoadPublication
