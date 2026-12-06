/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.AtomicPublication

open ScalarPublication
open IA64HelperEmitters (Host Metadata)
open IA64GenericTail (Abi Operation)

structure Instruction where
  qp : Pred
  target : Reg
  source : Reg
  base : Reg
  addend : Word
  width : Width
  kind : Kind
  release : Bool
  acquire : Bool

inductive Op where
  | localOp (op : LoadOp)
  | natBranch (base : Bool) (bank : Nat) (mask : Word)
  | natLabel (base : Bool)
  | movInputI64 (src : Reg64)
  | loadARI64 (ar : Nat)
  | rmw (target : Reg) (op : IR)
  deriving DecidableEq

def rwAccess : Word := (1#64 <<< 33#64) ||| (1#64 <<< 34#64)

def cNat (host : Host) (abi : Abi) (site : Nat) (p : Position) (r : Reg) (base : Bool) :
    KnownNaT → List Op
  | .clear => []
  | known =>
    let fail := ([LoadOp.mov .ip (.imm p.address)] ++
      (IA64GenericTail.cEmitHelper host abi site (.raiseNaT rwAccess (ipWithSlot p))).map LoadOp.check).map Op.localOp
    if known = .set then fail else [.natBranch base (r.val / 64) (oneBit r)] ++ fail ++ [.natLabel base]

def natIR (abi : Abi) (site : Nat) (p : Position) (r : Reg) (base : Bool) : KnownNaT → List Op
  | .clear => []
  | known =>
    let fail := ([LoadOp.mov .ip (.imm p.address)] ++
      (IA64GenericTail.emitHelper abi site (.raiseNaT 0x600000000 (ipWithSlot p))).map LoadOp.check).map Op.localOp
    match known with
    | .set => fail
    | .unknown => [.natBranch base (r.val / 64) (oneBit r)] ++ fail ++ [.natLabel base]
    | .clear => []

theorem natMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (r : Reg) (base : Bool)
    (known : KnownNaT) :
    cNat host abi site p r base known = natIR abi site p r base known := by
  cases known <;> simp [cNat, natIR, IA64GenericTail.helperPublication] <;> rfl

def semaphoreInfo : Metadata :=
  ⟨"helper_info_check_semaphore_access", "helper_check_semaphore_access",
    "void (CPUArchState *, uint64_t)", "check_semaphore_access", 304, 2⟩

def checks (publish : FaultKind → Nat → BitVec 32 → Word → List Operation)
    (semaphore : List Operation) (site : Nat) (p : Position) (w : Width)
    (o : LoadOptions) (access : Word) (info : BitVec 32) : List Op :=
  let dbg := syncIP p ++ (publish .debug site (BitVec.ofNat 32 w.bytes) access).map LoadOp.check
  let debugOps := if o.debug.dynamic then [.and (.masked .debug) .psr (.imm 0x1000000),
      .brcondEq (.masked .debug) (.imm 0) .debug] ++ dbg ++ [.label .debug]
    else if o.debug.enabled then dbg else []
  let alignOps := if w = .w1 then [] else alignGuard w o.extractNaturalMask ++ syncIP p ++
    (publish .alignment (site + 1) info access).map LoadOp.check ++ [.label .align]
  (debugOps ++ alignOps ++ syncIP p ++ semaphore.map LoadOp.check).map .localOp

def cChecks (host : Host) (abi : Abi) (site : Nat) (p : Position) (w : Width) (o : LoadOptions) :
    List Op :=
  let fault := fun kind id bytes access =>
    cMemoryFault host abi id kind (.memoryAddress 0) bytes access (ipWithSlot p)
  let sem := IA64GenericTail.cAppendCall abi (site + 2) []
    [⟨.ptr, .env⟩, ⟨.i64, .memoryAddress 0⟩] semaphoreInfo
  checks fault sem site p w o rwAccess ((cAlignInfo w &&& 0xffff) ||| 0x50000)

def checksIR (abi : Abi) (site : Nat) (p : Position) (w : Width) (o : LoadOptions) : List Op :=
  let fault := fun kind id bytes access =>
    expectedMemoryFault abi id kind (.memoryAddress 0) bytes access (ipWithSlot p)
  let sem := IA64GenericTail.appendCall abi (site + 2) []
    [⟨.ptr, .env⟩, ⟨.i64, .memoryAddress 0⟩] semaphoreInfo
  checks fault sem site p w o 0x600000000 (0x40000 + alignInfo w)

theorem checksMatch (host : Host) (abi : Abi) (site : Nat) (p : Position) (w : Width) (o : LoadOptions) :
    cChecks host abi site p w o = checksIR abi site p w o := by
  cases w <;> simp only [cChecks, checksIR, memoryFaultTyped, IA64GenericTail.callPublication] <;> rfl

def usesImmediate (i : Instruction) : Bool := i.kind == .fetchAdd && i.addend != 0

def operand (i : Instruction) : Reg64 :=
  if usesImmediate i then .imm i.addend else grRef i.source

def cAtomBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (i : Instruction)
    (o : LoadOptions) (c : Context) : List Op :=
  [.localOp (.mov .address (grRef i.base))] ++
    cNat host abi site p i.base true (o.knownNaT i.base) ++
    (if usesImmediate i then [] else cNat host abi (site + 1) p i.source false (o.knownNaT i.source)) ++
    [.movInputI64 (operand i)] ++ cChecks host abi (site + 2) p i.width o ++
    (if i.kind = .cmpxchg then [.loadARI64 32] else []) ++
    (cRmw host abi (site + 5) i.kind i.width {c with release := i.release, acquire := i.acquire}).map (.rmw i.target) ++
    (clearNat o i.target (o.knownNaT i.target)).map .localOp

def atomBody (abi : Abi) (site : Nat) (p : Position) (i : Instruction) (o : LoadOptions)
    (c : Context) : List Op :=
  [.localOp (.mov .address (grRef i.base))] ++
    natIR abi site p i.base true (o.knownNaT i.base) ++
    (if usesImmediate i then [] else natIR abi (site + 1) p i.source false (o.knownNaT i.source)) ++
    [.movInputI64 (operand i)] ++ checksIR abi (site + 2) p i.width o ++
    (if i.kind = .cmpxchg then [.loadARI64 32] else []) ++
    (emittedRmw abi (site + 5) i.kind i.width {c with release := i.release, acquire := i.acquire}).map (.rmw i.target) ++
    (clearNat o i.target (o.knownNaT i.target)).map .localOp

theorem atomBodyMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (i : Instruction)
    (o : LoadOptions) (c : Context) (abi64 : abi.pointer64 = true)
    (entry : 0 < c.probe.caps.entryBytes ∧ c.probe.caps.entryBytes < 2 ^ 64) :
    cAtomBody host abi site p i o c = atomBody abi site p i o c := by
  have selected := selectedRmw host abi (site + 5) i.kind i.width
    {c with release := i.release, acquire := i.acquire} abi64 entry
  simp [cAtomBody, atomBody, natMatches, checksMatch, selected]

def issue (frameOps body : List Op) (p : Pred) (known : Option Bool) : List Op :=
  if known = some false then []
  else
    if hasDynamicPredicate p known then
      [.localOp (.brcondEq (.predicate p) (.imm 0) .predicate)] ++ frameOps ++ body ++
        [.localOp (.label .predicate)]
    else frameOps ++ body

def cAtomIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (i : Instruction)
    (o : LoadOptions) (c : Context) (cache : FrameCache) : List Op :=
  issue ((cFrame host abi site p i.target .frameDest (o.knownPredicate == some true) cache).1.map .localOp)
    (cAtomBody host abi (site + 1) p i o c) i.qp o.knownPredicate

def atomIssue (abi : Abi) (site : Nat) (p : Position) (i : Instruction)
    (o : LoadOptions) (c : Context) (cache : FrameCache) : List Op :=
  issue ((frame abi site p i.target .frameDest (o.knownPredicate == some true) cache).1.map .localOp)
    (atomBody abi (site + 1) p i o c) i.qp o.knownPredicate

theorem atomIssueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (i : Instruction)
    (o : LoadOptions) (c : Context) (cache : FrameCache) (abi64 : abi.pointer64 = true)
    (entry : 0 < c.probe.caps.entryBytes ∧ c.probe.caps.entryBytes < 2 ^ 64) :
    cAtomIssue host abi site p i o c cache = atomIssue abi site p i o c cache := by
  simp only [cAtomIssue, atomIssue, frameMatches, atomBodyMatches _ _ _ _ _ _ _ abi64 entry]

end TcgMemory.AtomicPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation
open TcgMemory.AtomicPublication (Kind Instruction)

structure AtomicLayout where
  kind : Kind
  width : Width
  acq : BitVec 6
  rel : Option (BitVec 6)

def AtomicLayout.form (p : AtomicLayout) : Form :=
  .semaphore p.acq p.rel (p.kind == .fetchAdd)

inductive AtomicOpcode where
  | xchg1 | xchg2 | xchg4 | xchg8
  | cmpxchg1 | cmpxchg2 | cmpxchg4 | cmpxchg8
  | fetchadd4 | fetchadd8

def AtomicOpcode.layout : AtomicOpcode → AtomicLayout
  | .xchg1 => ⟨.xchg, .w1, 8, none⟩
  | .xchg2 => ⟨.xchg, .w2, 9, none⟩
  | .xchg4 => ⟨.xchg, .w4, 10, none⟩
  | .xchg8 => ⟨.xchg, .w8, 11, none⟩
  | .cmpxchg1 => ⟨.cmpxchg, .w1, 0, some 4⟩
  | .cmpxchg2 => ⟨.cmpxchg, .w2, 1, some 5⟩
  | .cmpxchg4 => ⟨.cmpxchg, .w4, 2, some 6⟩
  | .cmpxchg8 => ⟨.cmpxchg, .w8, 3, some 7⟩
  | .fetchadd4 => ⟨.fetchAdd, .w4, 18, some 22⟩
  | .fetchadd8 => ⟨.fetchAdd, .w8, 19, some 23⟩

def atomicWire : AtomicOpcode → Word → Word → Word → BitVec 2 → Observation
  | .xchg1 => bundleXCHG1
  | .xchg2 => bundleXCHG2
  | .xchg4 => bundleXCHG4
  | .xchg8 => bundleXCHG8
  | .cmpxchg1 => bundleCMPXCHG1
  | .cmpxchg2 => bundleCMPXCHG2
  | .cmpxchg4 => bundleCMPXCHG4
  | .cmpxchg8 => bundleCMPXCHG8
  | .fetchadd4 => bundleFETCHADD4
  | .fetchadd8 => bundleFETCHADD8

theorem atomicDecoder (k : AtomicOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit k.layout.form (atomicWire k) := by
  cases k
  case xchg1 => exact XCHG1_complete
  case xchg2 => exact XCHG2_complete
  case xchg4 => exact XCHG4_complete
  case xchg8 => exact XCHG8_complete
  case cmpxchg1 => exact CMPXCHG1_complete
  case cmpxchg2 => exact CMPXCHG2_complete
  case cmpxchg4 => exact CMPXCHG4_complete
  case cmpxchg8 => exact CMPXCHG8_complete
  case fetchadd4 => exact FETCHADD4_complete
  case fetchadd8 => exact FETCHADD8_complete

def legalAtomic (k : AtomicOpcode) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit k.layout.form s.low s.high s.index

def recordAtom (p : AtomicLayout) (wire : Observation) : Instruction :=
  let v := recordFields wire
  ⟨predValue v.qp, regValue v.r1, regValue v.r2, regValue v.r3, wire.extractLsb' 82 64,
    p.width, p.kind, v.release, v.acquire⟩

def expectedAtom (p : AtomicLayout) (raw : Slot) : Instruction :=
  let x6 := raw.extractLsb' 30 6
  let fetch := p.kind == .fetchAdd
  ⟨predValue (raw.extractLsb' 0 6), regValue (raw.extractLsb' 6 7),
    regValue (if fetch then 0 else raw.extractLsb' 13 7), regValue (raw.extractLsb' 20 7),
    if fetch then inc3 raw else 0, p.width, p.kind,
    p.rel.isSome && p.rel.getD 0 == x6, x6 == p.acq⟩

private theorem atomImm (acq : BitVec 6) (rel : Option (BitVec 6)) (fetch : Bool) (raw : Slot) :
    (aRecordTail (.semaphore acq rel fetch) raw).extractLsb' 82 64 =
      aImm (.semaphore acq rel fetch) raw := by
  dsimp only [aRecordTail]
  generalize aImm (.semaphore acq rel fetch) raw = value
  bv_decide

private theorem atomFlags (p : AtomicLayout) (r : Slot) :
    let tail := aRecordTail p.form r
    tail.getLsbD 14 = (r.extractLsb' 30 6 == p.acq) ∧
    tail.getLsbD 13 = (p.rel.isSome && p.rel.getD 0 == r.extractLsb' 30 6) := by
  rcases p with ⟨k, w, acq, release⟩
  simp only [AtomicLayout.form, aRecordTail, BitVec.getLsbD_append, memAcquire, memRelease,
    hasExtension]
  cases release <;> simp [Option.isSome, Option.getD] <;> bv_decide

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
set_option synthInstance.maxHeartbeats 2000000 in
private theorem atomRecordMatches (p : AtomicLayout) (r : Slot) (ip : Word) (index : BitVec 8) :
    recordAtom p (aRecord p.form mUnit r ip index) = expectedAtom p r := by
  obtain ⟨acq, rel⟩ := atomFlags p r
  have imm : (aRecordTail p.form r).extractLsb' 82 64 = aImm p.form r :=
    atomImm p.acq p.rel (p.kind == .fetchAdd) r
  have qp : (aQualifier p.form r).extractLsb' 0 6 = r.extractLsb' 0 6 := by
    rcases p with ⟨k, w, a, l⟩
    cases k <;> exact qpField _
  have dst : (aR1 p.form r).extractLsb' 0 7 = r.extractLsb' 6 7 := by
    rcases p with ⟨k, w, a, l⟩
    cases k <;> exact grField _
  have src : (aR2 p.form r).extractLsb' 0 7 =
      (if p.kind == .fetchAdd then 0 else r.extractLsb' 13 7) := by
    rcases p with ⟨k, w, a, l⟩
    cases k <;> first | exact grField _ | rfl
  have base : (aR3 p.form r).extractLsb' 0 7 = r.extractLsb' 20 7 := by
    rcases p with ⟨k, w, a, l⟩
    cases k <;> exact grField _
  have increment : aImm p.form r = (if p.kind == .fetchAdd then inc3 r else 0) := by
    rcases p with ⟨k, w, a, l⟩
    cases k <;> rfl
  unfold recordAtom expectedAtom
  rw [recordProjection, recordImmediate, acq, rel, imm, qp, dst, src, base, increment]

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem atomicSelected (k : AtomicOpcode) (s : SlotInput) (legal : legalAtomic k s) :
    let wire := atomicWire k s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ recordAtom k.layout wire = expectedAtom k.layout (raw s) := by
  dsimp
  have bound := atomicDecoder k s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := by cases k <;> exact u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  exact atomRecordMatches _ _ _ _

end TcgMemory.Encoded

namespace TcgMemory.AtomicPublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | operation (op : Op)
  deriving DecidableEq

def options (o : LoadOptions) (s : Encoded.SlotInput) (ext : Caps)
    (exitAfterBundle : Bool) : Context :=
  ⟨{o.plumbing with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig},
    o.native, ext, exitAfterBundle, false, false⟩

def cAtomicSlot (host : Host) (abi : Abi) (site : Nat) (k : Encoded.AtomicOpcode) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word) (ext : Caps)
    (exitAfterBundle : Bool) : Option (List SlotOp) :=
  let wire := Encoded.atomicWire k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let atom := Encoded.recordAtom k.layout wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cAtomIssue host abi (site + 5) (positionOf s) atom (loadControls s c z o opts)
      (options opts s ext exitAfterBundle) cache
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.map .operation ++
      (IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext).map .control)
  else none

def atomicSlot (abi : Abi) (site : Nat) (k : Encoded.AtomicOpcode) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word) (ext : Caps)
    (exitAfterBundle : Bool) : List SlotOp :=
  let atom := Encoded.expectedAtom k.layout (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := atomIssue abi (site + 5) (positionOf s) atom (loadControls s c z o opts)
    (options opts s ext exitAfterBundle) cache
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.map .operation ++
    (IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext).map .control

theorem wholeAtomic (k : Encoded.AtomicOpcode) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context)
    (ri : Option (BitVec 8)) (z o : Word) (opts : LoadOptions) (cache : FrameCache)
    (tb : TbContext) (pcNext : Word) (ext : Caps) (exitAfterBundle : Bool)
    (legal : Encoded.legalAtomic k s) (abi64 : abi.pointer64 = true)
    (entry : 0 < opts.native.caps.entryBytes ∧ opts.native.caps.entryBytes < 2 ^ 64) :
    cAtomicSlot host abi site k s state ctx ri z o opts cache tb pcNext ext exitAfterBundle =
      some (atomicSlot abi site k s state ctx ri z o opts cache tb pcNext ext exitAfterBundle) := by
  obtain ⟨selected, atom⟩ := Encoded.atomicSelected k s legal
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
  simp only [cAtomicSlot, atomicSlot, selected, if_true, atom, context,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [atomIssueMatches _ _ _ _ _ _ _ _ abi64 entry, IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev xchg1Publication := wholeAtomic .xchg1
abbrev xchg2Publication := wholeAtomic .xchg2
abbrev xchg4Publication := wholeAtomic .xchg4
abbrev xchg8Publication := wholeAtomic .xchg8
abbrev cmpxchg1Publication := wholeAtomic .cmpxchg1
abbrev cmpxchg2Publication := wholeAtomic .cmpxchg2
abbrev cmpxchg4Publication := wholeAtomic .cmpxchg4
abbrev cmpxchg8Publication := wholeAtomic .cmpxchg8
abbrev fetchadd4Publication := wholeAtomic .fetchadd4
abbrev fetchadd8Publication := wholeAtomic .fetchadd8

end TcgMemory.AtomicPublication
