/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.WideComparePublication

open ScalarPublication AtomicPublication
open IA64GenericTail (Abi Operation Operand Ref)
open IA64HelperEmitters (Host Metadata compiled_read_ar compiled_cmp8xchg16)

def readARInfo : Metadata :=
  ⟨"helper_info_read_ar", "helper_read_ar",
    "uint64_t (CPUArchState *, uint32_t)", "read_ar", 180, 1⟩

def wideCompareInfo : Metadata :=
  ⟨"helper_info_cmp8xchg16", "helper_cmp8xchg16",
    "uint64_t (CPUArchState *, uint64_t, uint64_t, uint64_t, uint64_t)", "cmp8xchg16", 149812, 0⟩

abbrev Publish := Nat → List Operand → List Operand → Metadata → List Operation

def register (r : Reg) : Operand := ⟨.i64, .gr r⟩
def registerSource (r : Reg) : Operand := if r = 0 then ⟨.i64, .i64 0⟩ else register r

def arOutput : List Operand := [⟨.i64, .atomicOperand 4⟩]

def readARArgs : List Operand := [⟨.ptr, .env⟩, ⟨.i32, .i32 25⟩]

def semaphoreArgs (base : Reg) : List Operand := ⟨.ptr, .env⟩ :: [registerSource base]

def cmpArgs (base source : Reg) : List Operand :=
  semaphoreArgs base ++ [⟨.i64, role .ccv⟩, registerSource source, ⟨.i64, .atomicOperand 4⟩]

inductive WideOp where
  | op (op : AtomicPublication.Op)
  | call (op : Operation)
  deriving DecidableEq

def localOps (ops : List LoadOp) : List WideOp := ops.map (fun op => .op (.localOp op))

def wideDebug (publish : Ref → BitVec 32 → Word → List Operation) (p : Position)
    (o : LoadOptions) (access : Word) : List WideOp :=
  let body := syncIP p ++ (publish (.memoryAddress 0) 16 access).map LoadOp.check
  localOps (if o.debug.dynamic then [.and (.masked .debug) .psr (.imm 0x1000000),
    .brcondEq (.masked .debug) (.imm 0) .debug] ++ body ++ [.label .debug]
    else if o.debug.enabled then body else [])

def wideAlign (publish : Ref → BitVec 32 → Word → List Operation) (p : Position)
    (i : Instruction) (o : LoadOptions) (info : BitVec 32) (access : Word) : List WideOp :=
  let base := grRef i.base
  localOps ([if o.extractNaturalMask then .extract (.masked .align) base 0 3
    else .and (.masked .align) base (.imm 7), .brcondEq (.masked .align) (.imm 0) .align] ++
    syncIP p ++ (publish (registerSource i.base).ref info access).map LoadOp.check ++ [.label .align])

def fencedHelper (publish : Publish) (metadata : Metadata) (site : Nat) (i : Instruction) : List WideOp :=
  (if i.release then localOps (memOps i.target (explicitMB 0x2c)) else []) ++
  (publish site [register i.target] (cmpArgs i.base i.source) metadata).map WideOp.call ++
  (if i.acquire then localOps (memOps i.target (explicitMB 0x15)) else [])

def cBody (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (i : Instruction) (o : LoadOptions) : List WideOp :=
  let pub := IA64GenericTail.cAppendCall abi
  (cNat host abi site p i.base true (o.knownNaT i.base)).map .op ++
  (cNat host abi (site + 1) p i.source false (o.knownNaT i.source)).map .op ++
  localOps [.and .address (grRef i.base) (.imm (~~~8#64))] ++
  wideDebug (fun addr len access => cMemoryFault host abi (site + 2) .debug addr len access (ipWithSlot p)) p o rwAccess ++
  wideAlign (fun addr len access => cMemoryFault host abi (site + 3) .alignment addr len access (ipWithSlot p))
    p i o ((cAlignInfo .w8 &&& 0xffff) ||| 0x50000) rwAccess ++
  localOps (syncIP p) ++ (pub (site + 4) [] (semaphoreArgs i.base) semaphoreInfo).map .call ++
  [.op (.loadARI64 32)] ++ (pub (site + 5) arOutput readARArgs (compiled_read_ar host).metadata).map .call ++
  fencedHelper pub (compiled_cmp8xchg16 host).metadata (site + 6) i ++ localOps (clearNat o i.target (o.knownNaT i.target))

def bodyIR (abi : Abi) (site : Nat) (p : Position) (i : Instruction) (o : LoadOptions) : List WideOp :=
  let pub := IA64GenericTail.appendCall abi
  (natIR abi site p i.base true (o.knownNaT i.base)).map .op ++
  (natIR abi (site + 1) p i.source false (o.knownNaT i.source)).map .op ++
  localOps [.and .address (grRef i.base) (.imm 0xfffffffffffffff7)] ++
  wideDebug (fun addr len access => expectedMemoryFault abi (site + 2) .debug addr len access (ipWithSlot p)) p o 0x600000000 ++
  wideAlign (fun addr len access => expectedMemoryFault abi (site + 3) .alignment addr len access (ipWithSlot p))
    p i o 0x50808 0x600000000 ++
  localOps (syncIP p) ++ (pub (site + 4) [] (semaphoreArgs i.base) semaphoreInfo).map .call ++
  [.op (.loadARI64 32)] ++ (pub (site + 5) arOutput readARArgs readARInfo).map .call ++
  fencedHelper pub wideCompareInfo (site + 6) i ++ localOps (clearNat o i.target (o.knownNaT i.target))

theorem bodyMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (i : Instruction) (o : LoadOptions) : cBody host abi site p i o = bodyIR abi site p i o := by
  simp only [cBody, bodyIR, natMatches, memoryFaultTyped, IA64GenericTail.callPublication]
  have publisher : IA64GenericTail.cAppendCall abi = IA64GenericTail.appendCall abi := by
    funext site outs args info
    exact IA64GenericTail.callPublication _ _ _ _ _
  rw [publisher]
  cases host <;> rfl

def gate (i : Instruction) (known : Option Bool) (enabled : Bool)
    (fault body : List WideOp) : Bool × List WideOp :=
  if known = some false then (true, [])
  else
    let generated := if enabled then body else fault
    if hasDynamicPredicate i.qp known then
      (true, localOps [.brcondEq (.predicate i.qp) (.imm 0) .predicate] ++
        generated ++ localOps [.label .predicate])
    else (enabled, generated)

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (i : Instruction) (o : LoadOptions) (cache : FrameCache) (cpuid4 : Word) : Bool × List WideOp :=
  let body := localOps (cFrame host abi site p i.target .frameDest (o.knownPredicate == some true) cache).1 ++
    cBody host abi (site + 1) p i o
  gate i o.knownPredicate ((cpuid4 &&& 4) != 0) (localOps (cIllegal host abi site p)) body

def issueIR (abi : Abi) (site : Nat) (p : Position) (i : Instruction)
    (o : LoadOptions) (cache : FrameCache) (cpuid4 : Word) : Bool × List WideOp :=
  let body := localOps (frame abi site p i.target .frameDest (o.knownPredicate == some true) cache).1 ++
    bodyIR abi (site + 1) p i o
  gate i o.knownPredicate (cpuid4.getLsbD 2) (localOps (illegal abi site p)) body

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (i : Instruction) (o : LoadOptions) (cache : FrameCache) (cpuid4 : Word) :
    cIssue host abi site p i o cache cpuid4 = issueIR abi site p i o cache cpuid4 := by
  have ao : ((cpuid4 &&& 4) != 0) = cpuid4.getLsbD 2 := by bv_decide
  simp only [cIssue, issueIR, ao, frameMatches, bodyMatches, illegalMatches]

end TcgMemory.WideComparePublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation
open AtomicPublication (Instruction)

def wideLayout : AtomicLayout := ⟨.cmpxchg, .w8, 32, some 36⟩

def legalWideCompare (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit wideLayout.form s.low s.high s.index

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem wideCompareSelected (s : SlotInput) (legal : legalWideCompare s) :
    let wire := bundleCMP8XCHG16 s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ recordAtom wideLayout wire = expectedAtom wideLayout (raw s) := by
  dsimp
  have dec : BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      wideLayout.form bundleCMP8XCHG16 := CMP8XCHG16_withFeature.1
  have bound := dec s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  exact atomRecordMatches _ _ _ _

end TcgMemory.Encoded

namespace TcgMemory.WideComparePublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)
open FullDecodeImplementation (bundleCMP8XCHG16)

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | operation (op : WideOp)
  deriving DecidableEq

def cWideSlot (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext cpuid4 : Word) :
    Option (List SlotOp) :=
  let wire := bundleCMP8XCHG16 s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let atom := Encoded.recordAtom Encoded.wideLayout wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) atom (loadControls s c z o opts) cache cpuid4
    let post := if body.1 then IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext else []
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.2.map .operation ++
      post.map .control)
  else none

def wideSlot (abi : Abi) (site : Nat) (s : Encoded.SlotInput) (state : IA64Slot.State)
    (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext cpuid4 : Word) : List SlotOp :=
  let atom := Encoded.expectedAtom Encoded.wideLayout (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) atom (loadControls s c z o opts) cache cpuid4
  let post := if body.1 then IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext else []
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.2.map .operation ++
    post.map .control

theorem cmp8xchg16Publication (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext cpuid4 : Word)
    (legal : Encoded.legalWideCompare s) :
    cWideSlot host abi site s state ctx ri z o opts cache tb pcNext cpuid4 =
      some (wideSlot abi site s state ctx ri z o opts cache tb pcNext cpuid4) := by
  obtain ⟨selected, atom⟩ := Encoded.wideCompareSelected s legal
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
  simp only [cWideSlot, wideSlot, selected, if_true, atom, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

end TcgMemory.WideComparePublication
