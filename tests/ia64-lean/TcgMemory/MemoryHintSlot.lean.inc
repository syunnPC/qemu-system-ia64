/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.MemoryHintPublication

open ScalarPublication
open IA64HelperEmitters (Host Metadata)
open IA64GenericTail (Abi Operand Operation Ref)

inductive Kind where
  | invala | fetch | fetchFault | cache | cacheInstruction | probeRead | probeWrite | probeReadWrite
  deriving DecidableEq

inductive Call where
  | invala | fetch | cache | probe | probeFault
  deriving DecidableEq

inductive Op where
  | ordinary (op : LoadOp)
  | natBranch (site : Nat) (bank : Nat) (mask : Word)
  | natLabel (site : Nat)
  | andPSREdI64 (mask : Word)
  | brcondEdNonzeroI64 (value : Word)
  | edLabel
  | moveResultI64 (target : Reg)
  | helper (op : Operation)
  deriving DecidableEq

structure Operands where
  gp : Load
  probeSource : Reg
  level : Word
  immediate : Bool
  faulting : Bool

def locals (ops : List LoadOp) : List Op := ops.map .ordinary

def metadata (host : Host) : Call → Metadata
  | .invala => (IA64HelperEmitters.compiled_invala host).metadata
  | .fetch => (IA64HelperEmitters.compiled_lfetch_fault host).metadata
  | .cache => (IA64HelperEmitters.compiled_fc host).metadata
  | .probe => (IA64HelperEmitters.compiled_probe host).metadata
  | .probeFault => (IA64HelperEmitters.compiled_probe_fault host).metadata

def declaration : Call → IA64HelperEmitters.Declaration
  | .invala => ⟨"invala", .noResult, [.env], 1⟩
  | .fetch => ⟨"lfetch_fault", .noResult, [.env, .i64, .i64, .i32], 0⟩
  | .cache => ⟨"fc", .noResult, [.env, .i64, .i32], 0⟩
  | .probe => ⟨"probe", .i64, [.env, .i64, .i32, .i64], 0⟩
  | .probeFault => ⟨"probe_fault", .noResult, [.env, .i64, .i32, .i32, .i64], 0⟩

theorem metadataMatches (host : Host) (h : Call) :
    metadata host h = IA64HelperEmitters.expectedMetadata (declaration h) := by
  cases host <;> cases h <;> decide

abbrev Publish := Nat → Call → List Operand → List Operand → List Op

def cPublish (host : Host) (abi : Abi) : Publish := fun n h outs ins =>
  (IA64GenericTail.cAppendCall abi n outs ins (metadata host h)).map .helper

def publish (abi : Abi) : Publish := fun n h outs ins =>
  (IA64GenericTail.appendCall abi n outs ins (IA64HelperEmitters.expectedMetadata (declaration h))).map .helper

theorem callsMatch (host : Host) (abi : Abi) : cPublish host abi = publish abi := by
  funext site h outs ins
  simp only [cPublish, publish, metadataMatches, IA64GenericTail.callPublication]

abbrev ptr : Operand := ⟨.ptr, .env⟩
def int (value : BitVec 32) : Operand := ⟨.i32, .i32 value⟩
def long (value : Ref) : Operand := ⟨.i64, value⟩
def gr (r : Reg) : Ref := if r = 0 then .i64 0 else .gr r

def natCode (emit : Word → List Operation) (p : Position) (site : Nat) (r : Reg)
    (status : KnownNaT) (isr : Word) : List Op :=
  let fault := locals [.mov .ip (.imm p.address)] ++ (emit isr).map .helper
  match status with
  | .clear => []
  | .set => fault
  | .unknown => [.natBranch site (r.val / 64) (oneBit r)] ++ fault ++ [.natLabel site]

abbrev NatCheck := Nat → Reg → KnownNaT → Word → List Op

def cNat (host : Host) (abi : Abi) (p : Position) : NatCheck := fun site r known isr =>
  natCode (fun access => IA64GenericTail.cEmitHelper host abi site (.raiseNaT access (ipWithSlot p)))
    p site r known (isr ||| (1#64 <<< 35#64))

def natIR (abi : Abi) (p : Position) : NatCheck := fun site r known isr =>
  natCode (fun access => IA64GenericTail.emitHelper abi site (.raiseNaT access (ipWithSlot p)))
    p site r known (isr ||| 0x800000000)

theorem natMatches (host : Host) (abi : Abi) (p : Position) : cNat host abi p = natIR abi p := by
  funext site r known isr
  have emit : (fun access => IA64GenericTail.cEmitHelper host abi site (.raiseNaT access (ipWithSlot p))) =
      (fun access => IA64GenericTail.emitHelper abi site (.raiseNaT access (ipWithSlot p))) := by
    funext access
    exact IA64GenericTail.helperPublication _ _ _ _
  simp only [cNat, natIR, emit]
  rfl

def probeBody (pub : Publish) (check : NatCheck) (site : Nat) (p : Position) (k : Kind)
    (i : Operands) (o : LoadOptions) : List Op :=
  let dest := i.gp.target
  let address := long (gr i.gp.base)
  let access := if i.immediate then long (.i64 (i.level &&& 3)) else long (gr i.probeSource)
  let write := int (if k = .probeRead then 0 else 1)
  let rw := int (if k = .probeReadWrite then 1 else 0)
  let isr : Word := match k with | .probeRead => 0x400000000 | .probeWrite => 0x200000000 | _ => 0x600000000
  let sourceCheck := if i.immediate then [] else
    check site i.probeSource (o.knownNaT i.probeSource) (isr ||| 2)
  let baseCheck := check (site + 1) i.gp.base (o.knownNaT i.gp.base) (isr ||| (if i.faulting then 5 else 2))
  let result := if i.faulting then pub (site + 2) .probeFault [] [ptr, address, write, rw, access]
    else pub (site + 2) .probe [long (.atomicOperand 65)] [ptr, address, write, access] ++
      if dest = 0 then [] else .moveResultI64 dest :: locals (clearNat o dest (o.knownNaT dest))
  sourceCheck ++ baseCheck ++ locals (syncIP p) ++ result

def lfetchBody (pub : Publish) (check : NatCheck) (site : Nat) (p : Position) (i : Operands)
    (o : LoadOptions) (faulting : Bool) (ed : Word) : List Op :=
  let l := i.gp
  let base := l.base
  let request := if faulting then [.andPSREdI64 ed, .brcondEdNonzeroI64 0] ++
    check site base (o.knownNaT base) 0x400000004 ++
    locals [.mov .ip (.imm (p.address &&& ~~~15#64))] ++
    pub (site + 1) .fetch []
      [ptr, long (.memoryAddress 0), long (.i64 (p.address &&& ~~~15#64)), int (slotArgument p)] ++ [.edLabel]
    else []
  locals (snapshots o l) ++ request ++ locals (writeback o l (o.knownNaT base))

def entered (pub : Publish) (check : NatCheck) (site : Nat) (p : Position) (k : Kind)
    (i : Operands) (o : LoadOptions) (ed : Word) : List Op :=
  match k with
  | .invala => if o.native.fullAlat then pub site .invala [] [ptr] else []
  | .fetch | .fetchFault => lfetchBody pub check site p i o (k == .fetchFault) ed
  | .cache | .cacheInstruction =>
    check site i.gp.base (o.knownNaT i.gp.base) 0x400000001 ++
      pub (site + 1) .cache [] [ptr, long (gr i.gp.base), int (if k = .cacheInstruction then 1 else 0)]
  | _ => probeBody pub check site p k i o

def frameRegister (k : Kind) (i : Operands) : Option Reg :=
  match k with
  | .fetch | .fetchFault => if updated i.gp.update then some i.gp.base else none
  | .probeRead | .probeWrite => if i.faulting then none else some i.gp.target
  | _ => none

def wrapped (i : Operands) (o : LoadOptions) (frameOps ops : List Op) : List Op :=
  if o.knownPredicate = some false then []
  else if hasDynamicPredicate i.gp.qp o.knownPredicate then
    locals [.brcondEq (.predicate i.gp.qp) (.imm 0) .predicate] ++ frameOps ++ ops ++
      locals [.label .predicate]
  else frameOps ++ ops

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (i : Operands) (o : LoadOptions) (cache : FrameCache) : List Op :=
  let frames := (frameRegister k i).toList.flatMap (fun r =>
    (cFrame host abi site p r .frameDest (o.knownPredicate == some true) cache).1)
  wrapped i o (locals frames)
    (entered (cPublish host abi) (cNat host abi p) (site + 1) p k i o (1#64 <<< 43#64))

def issueIR (abi : Abi) (site : Nat) (p : Position) (k : Kind) (i : Operands)
    (o : LoadOptions) (cache : FrameCache) : List Op :=
  let frames := (frameRegister k i).toList.flatMap (fun r =>
    (frame abi site p r .frameDest (o.knownPredicate == some true) cache).1)
  wrapped i o (locals frames)
    (entered (publish abi) (natIR abi p) (site + 1) p k i o 0x80000000000)

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (i : Operands) (o : LoadOptions) (cache : FrameCache) :
    cIssue host abi site p k i o cache = issueIR abi site p k i o cache := by
  simp only [cIssue, issueIR, frameMatches, callsMatch, natMatches]
  rfl

end TcgMemory.MemoryHintPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation
open MemoryHintPublication (Kind Operands)

def hintWire : Kind → Word → Word → Word → BitVec 2 → Observation
  | .invala => bundleINVALA
  | .fetch => cBundle remainingLFETCH pairLFETCH
  | .fetchFault => cBundle remainingLFETCH_FAULT pairLFETCH_FAULT
  | .cache => bundleFC
  | .cacheInstruction => bundleFC_I
  | .probeRead => cBundle remainingPROBE_R pairPROBE_R
  | .probeWrite => cBundle remainingPROBE_W pairPROBE_W
  | .probeReadWrite => cBundle remainingPROBE_RW pairPROBE_RW

def hintReference : Kind → Word → Word → Word → BitVec 2 → Observation
  | .invala => aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.mSystem 0 16 .noOperands)
  | .fetch => remainingBundle expectedLFETCH
  | .fetchFault => remainingBundle expectedLFETCH_FAULT
  | .cache => aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.mSystem 1 48 (.cacheFlush false))
  | .cacheInstruction =>
      aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.mSystem 1 48 (.cacheFlush true))
  | .probeRead => remainingBundle expectedPROBE_R
  | .probeWrite => remainingBundle expectedPROBE_W
  | .probeReadWrite => remainingBundle expectedPROBE_RW

theorem hintDecodes (kind : Kind) (s : SlotInput) :
    hintWire kind s.low s.high s.address s.index = hintReference kind s.low s.high s.address s.index := by
  cases kind
  case invala => exact INVALA_bundle_matches _ _ _ _
  case fetch => exact remainingLFETCH_bundle _ _ _ _
  case fetchFault => exact remainingLFETCH_FAULT_bundle _ _ _ _
  case cache => exact FC_bundle_matches _ _ _ _
  case cacheInstruction => exact FC_I_bundle_matches _ _ _ _
  case probeRead => exact remainingPROBE_R_bundle _ _ _ _
  case probeWrite => exact remainingPROBE_W_bundle _ _ _ _
  case probeReadWrite => exact remainingPROBE_RW_bundle _ _ _ _

def legalHint (kind : Kind) (s : SlotInput) : Prop :=
  validTemplate (templateBits s.low) = true ∧
    (hintReference kind s.low s.high s.address s.index).getLsbD 394 = true

-- The independent memory operand record encodes immediate/register updates
-- and the probe form flags in different positions. The consumer interprets
-- the flags only for the emitter family selected by the decode.
def hintOperands (wire : Observation) : Operands :=
  let f := recordFields wire
  let level := wire.extractLsb' 82 64
  ⟨⟨predValue f.qp, regValue f.r1, regValue f.r3, .w8, false, recordUpdate wire⟩,
    regValue f.r2, level, wire.getLsbD 4, wire.getLsbD 5⟩

end TcgMemory.Encoded

namespace TcgMemory.MemoryHintPublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | body (op : Op)
  deriving DecidableEq

def cHintSlot (host : Host) (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : Option (List SlotOp) :=
  let wire := Encoded.hintWire k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let params := Encoded.hintOperands wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) k params (loadControls s c z o opts) cache
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.map .body ++
      (IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext).map .control)
  else none

def hintSlotIR (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput) (state : IA64Slot.State)
    (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : List SlotOp :=
  let params := Encoded.hintOperands (Encoded.hintReference k s.low s.high s.address s.index)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) k params (loadControls s c z o opts) cache
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.map .body ++
    (IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext).map .control

theorem wholeHint (k : Kind) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word)
    (legal : Encoded.legalHint k s) :
    cHintSlot host abi site k s state ctx ri z o opts cache tb pcNext =
      some (hintSlotIR abi site k s state ctx ri z o opts cache tb pcNext) := by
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
  simp only [cHintSlot, hintSlotIR, Encoded.hintDecodes, legal.2, if_true, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev invalaPublication := wholeHint .invala
abbrev lfetchPublication := wholeHint .fetch
abbrev lfetchFaultPublication := wholeHint .fetchFault
abbrev fcPublication := wholeHint .cache
abbrev fcIPublication := wholeHint .cacheInstruction
abbrev probeRPublication := wholeHint .probeRead
abbrev probeWPublication := wholeHint .probeWrite
abbrev probeRwPublication := wholeHint .probeReadWrite

end TcgMemory.MemoryHintPublication
