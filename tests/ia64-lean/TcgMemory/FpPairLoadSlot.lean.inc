/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.FpPairLoadPublication

open ScalarPublication
open FpLoadPublication (Flags cFrTags frTags cFrWrite frWrite frTagsMatches frWriteMatches
  i64 i32 ptr imm loadTarget)
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi Operand Ref Operation)

abbrev Op := FpLoadPublication.Op

inductive Kind where
  | single | double | significand
  deriving DecidableEq

structure Pair where
  scalar : Load
  second : Reg

structure Options where
  fp : FpLoadPublication.Options
  directI128 : Bool
  extractParity : Bool

def bytes (k : Kind) : BitVec 32 := if k = .single then 8 else 16

def cDescriptor (k : Kind) : BitVec 32 := (3#32 <<< 16) ||| (bytes k <<< 8) ||| bytes k

def descriptor (k : Kind) : BitVec 32 := if k = .single then 0x30808 else 0x31010

theorem descriptorMatches (k : Kind) : cDescriptor k = descriptor k := by
  cases k <;> rfl

def localOps (ops : List LoadOp) : List Op := ops.map .scalar

def guards (debug : BitVec 32 → List Operation) (align : List Operation)
    (p : Position) (k : Kind) (o : Options) (site : Nat) : List Op :=
  let n := o.fp.fill
  let size := bytes k
  let dbg := FpStorePublication.debug (fun _ len => debug len) site p size (FpLoadFillPublication.alignOpts n)
  let plain := if n.extractAlign16 then LoadOp.extract (.masked .align) .address 0 size.toNat.log2
              else .and (.masked .align) .address (.imm ((size - 1).zeroExtend 64))
  dbg.map .fp ++ localOps [plain, .brcondEq (.masked .align) (.imm 0) .align] ++ localOps (syncIP p) ++
    align.map .call ++ localOps [.label .align]

def first : Ref := .atomicOperand 61
def second : Ref := .atomicOperand 62

def unpack (o : Options) (r : Ref) (upper : Bool) : Op :=
  if upper then .arithmeticI64 .shr r FpLoadPublication.source (imm 32)
  else if o.fp.extractLow32 then .extractI64 r FpLoadPublication.source 0 32
  else .arithmeticI64 .band r FpLoadPublication.source (imm 0xffffffff)

def putFr (tags : FpLoadPublication.Options → Reg → Bool → Bool → List Op) (o : Options) (k : Kind) (reg : Reg) (value : Ref) : List Op :=
  if reg.val ≤ 1 then [] else .writeFr reg value :: tags o.fp reg false (k == .significand)

def transfer (tags : FpLoadPublication.Options → Reg → Bool → Bool → List Op)
    (pub : FpLoadPublication.Publish) (site : Nat) (k : Kind) (l : Pair) (o : Options)
    (ordinary : List ScalarPublication.Op) (wide : List WideNative.Op) (probe : List ProbeOp) : List Op :=
  let big := o.fp.fill.scalar.plumbing.guestBig
  let set := fun site reg value =>
    pub site .unpackSingle [] [ptr, i32 (BitVec.ofNat 32 (reg : Reg).val), i64 value]
  let emitProbe := probe.map (fun step => FpLoadPublication.Op.memory none (.probe step))
  if k = .single then
    emitProbe ++ ordinary.map (fun op => FpLoadPublication.Op.memory none (.access (.scalar op))) ++
      [unpack o first big, unpack o second (!big)] ++ set site l.scalar.target first ++
      set (site + 1) l.second second
  else emitProbe ++ wide.map .wideMemory ++
    (if big then [.mov second (WideNative.pairRef .low), .mov first (WideNative.pairRef .high)]
     else [.mov first (WideNative.pairRef .low), .mov second (WideNative.pairRef .high)]) ++
    putFr tags o k l.scalar.target first ++ putFr tags o k l.second second

def cBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (i : Pair) (f : Flags) (o : Options) : List Op :=
  let l := i.scalar
  let n := o.fp.fill.scalar
  let rot := FpStorePublication.cPublish host abi site .rotate [] [ptr]
  let bankFault := IA64GenericTail.cEmitHelper host abi (site + 1) (.raiseException 31 p.address 0 (slotArgument p))
  let fault := fun kind loc len => cMemoryFault host abi loc kind (.memoryAddress 0) len
    (1#64 <<< 34#64) (ipWithSlot p)
  let align := guards (fault .debug (site + 3)) (fault .alignment (site + 4) (cDescriptor k)) p k o (site + 3)
  let admission := FpStorePublication.admissionBanks rot bankFault p
    (FpStorePublication.bank l.target ||| FpStorePublication.bank i.second)
    o.fp.fill.enabledBanks o.fp.fill.rotationSynced (FpLoadPublication.policy f)
  let nat := cNatCheck host abi (site + 2) p l.base (n.knownNaT l.base)
  let pub := FpLoadPublication.cPublish host abi
  let tcg := WideNative.cMemory abi (site + 6) true (.memoryAddress 0) ⟨o.directI128, n.plumbing⟩
  let probe := if n.native.virtualAddress && n.native.merced then
      probePreludeBytes (bytes k).toNat n.native.caps ++
        ((cAssist host abi (site + 7) (.mercedTouch (.memoryAddress 0) (bytes k))).map ProbeOp.helper) ++ [.setLabel .done]
    else []
  let loaded := transfer cFrTags pub (site + 8) k i o (qemuLd .w8 n.plumbing) tcg probe
  admission.map .fp ++ localOps [.mov .address (grRef l.base)] ++
    FpLoadPublication.body pub (site + 10) l f p o.fp (bytes k) (bytes k) (cDescriptor k)
      (localOps nat) align loaded (cFrWrite o.fp l.target true false ++ cFrWrite o.fp i.second true false)
      (cFrWrite o.fp l.target false (k == .significand) ++ cFrWrite o.fp i.second false (k == .significand))

def bodyIR (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (i : Pair) (f : Flags) (o : Options) : List Op :=
  let l := i.scalar
  let n := o.fp.fill.scalar
  let rot := FpStorePublication.publish abi site .rotate [] [ptr]
  let bankFault := IA64GenericTail.emitHelper abi (site + 1) (.raiseException 31 p.address 0 (slotArgument p))
  let fault := fun kind loc len => expectedMemoryFault abi loc kind (.memoryAddress 0) len
    0x400000000 (ipWithSlot p)
  let align := guards (fault .debug (site + 3)) (fault .alignment (site + 4) (descriptor k)) p k o (site + 3)
  let admission := FpStorePublication.admissionBanks rot bankFault p
    (FpStorePublication.bank l.target ||| FpStorePublication.bank i.second)
    o.fp.fill.enabledBanks o.fp.fill.rotationSynced (FpLoadPublication.policy f)
  let nat := natCheck abi (site + 2) p l.base (n.knownNaT l.base)
  let pub := FpLoadPublication.publish abi
  let tcg := WideNative.memoryIR abi (site + 6) true (.memoryAddress 0) ⟨o.directI128, n.plumbing⟩
  let probe := if n.native.virtualAddress && n.native.merced then
      probePreludeBytes (bytes k).toNat n.native.caps ++
        ((expectedAssist abi (site + 7) (.mercedTouch (.memoryAddress 0) (bytes k))).map ProbeOp.helper) ++ [.setLabel .done]
    else []
  let loaded := transfer frTags pub (site + 8) k i o (scalarPlan true .w8 n.plumbing) tcg probe
  admission.map .fp ++ localOps [.mov .address (grRef l.base)] ++
    FpLoadPublication.body pub (site + 10) l f p o.fp (bytes k) (bytes k) (descriptor k)
      (localOps nat) align loaded (frWrite o.fp l.target true false ++ frWrite o.fp i.second true false)
      (frWrite o.fp l.target false (k == .significand) ++ frWrite o.fp i.second false (k == .significand))

theorem bodyMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (i : Pair) (f : Flags) (o : Options) : cBody host abi site p k i f o = bodyIR abi site p k i f o := by
  have debug : (fun len => cMemoryFault host abi (site + 3) .debug (.memoryAddress 0) len
      (1#64 <<< 34#64) (ipWithSlot p)) = (fun len =>
      expectedMemoryFault abi (site + 3) .debug (.memoryAddress 0) len 0x400000000 (ipWithSlot p)) := by
    funext len
    exact memoryFaultTyped _ _ _ _ _ _ _ _
  have tags : cFrTags = frTags := by
    funext o r n s
    exact frTagsMatches o r n s
  simp only [cBody, bodyIR, descriptorMatches, debug, FpStorePublication.callsMatch,
    frWriteMatches, tags,
    IA64GenericTail.helperPublication, FpLoadPublication.callsMatch, assistTyped, memoryFaultTyped,
    WideNative.memoryMatches, natCheckMatches, (genericPublication .w8 o.fp.fill.scalar.plumbing).1]
  rfl

end TcgMemory.FpPairLoadPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation
open FpPairLoadPublication (Kind Pair)

def pairWidth : Kind → BitVec 2
  | .significand => 1
  | .single => 2
  | .double => 3

def pairWire : Kind → Word → Word → Word → BitVec 2 → Observation
  | .significand => bundleLDFP8
  | .single => bundleLDFPS
  | .double => bundleLDFPD

theorem pairDecoder (k : Kind) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.fpPair (pairWidth k)) (pairWire k) := by
  cases k
  case single => exact LDFPS_complete
  case double => exact LDFPD_complete
  case significand => exact LDFP8_complete

def legalFpPair (k : Kind) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.fpPair (pairWidth k))
    s.low s.high s.index

def recordPair (wire : Observation) : Pair :=
  ⟨recordLoadVariant .w8 wire, regValue (wire.extractLsb' 202 7)⟩

def expectedPair (k : Kind) (r : Slot) : Pair :=
  let delta := if k = .single then 8 else 16
  ⟨⟨predValue (r.extractLsb' 0 6), regValue (r.extractLsb' 6 7), regValue (r.extractLsb' 20 7),
    .w8, false, if r.getLsbD 36 then .immediate delta else .none⟩, regValue (r.extractLsb' 13 7)⟩

private theorem pairFields (k : Kind) (r : Slot) :
    let t := aRecordTail (.fpPair (pairWidth k)) r
    t.getLsbD 16 = false ∧ t.getLsbD 15 = r.getLsbD 36 ∧ t.getLsbD 14 = false ∧
      t.extractLsb' 82 64 = aImm (.fpPair (pairWidth k)) r := by
  dsimp only [aRecordTail, updateByRegister, updateByImmediate, memAcquire]
  generalize aImm (.fpPair (pairWidth k)) r = data
  bv_decide

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
private theorem pairRecord (k : Kind) (r : Slot) (ip : Word) (ix : BitVec 8) :
    recordPair (aRecord (.fpPair (pairWidth k)) mUnit r ip ix) = expectedPair k r := by
  have ⟨reg, imm, acq, addend⟩ := pairFields k r
  have qp : (aQualifier (.fpPair (pairWidth k)) r).extractLsb' 0 6 = r.extractLsb' 0 6 := qpField _
  have dst : (aR1 (.fpPair (pairWidth k)) r).extractLsb' 0 7 = r.extractLsb' 6 7 := grField _
  have base : (aR3 (.fpPair (pairWidth k)) r).extractLsb' 0 7 = r.extractLsb' 20 7 := grField _
  have source : (aR2 (.fpPair (pairWidth k)) r).extractLsb' 0 7 = r.extractLsb' 13 7 := grField _
  have rf := congrArg DecodedFields.r2 (recordProjection (.fpPair (pairWidth k)) r ip ix)
  change (aRecord (.fpPair (pairWidth k)) mUnit r ip ix).extractLsb' 202 7 =
      (aR2 (.fpPair (pairWidth k)) r).extractLsb' 0 7 at rf
  unfold recordPair recordLoadVariant expectedPair
  rw [recordProjection, qp, dst, base, acq, rf, source]
  unfold recordUpdate
  rw [recordLowBit _ _ _ _ 16 (by decide), recordLowBit _ _ _ _ 15 (by decide), reg, imm]
  simp only [Bool.false_eq_true, if_false]
  by_cases post : r.getLsbD 36 = true
  · have bit : r.extractLsb' 36 1 = 1 := by bv_decide
    rw [if_pos post, if_pos post, recordImmediate, addend]
    simp only [aImm, bit, if_true]
    cases k <;> rfl
  · rw [if_neg post, if_neg post]

private theorem pairModes (k : Kind) (r : Slot) (ip : Word) (ix : BitVec 8) :
    fpModes (aRecord (.fpPair (pairWidth k)) mUnit r ip ix) = sdModes r := by
  unfold fpModes sdModes
  have bits (b : Nat) (localBit : b < 194) :=
    recordLowBit (.fpPair (pairWidth k)) r ip ix b localBit
  rw [bits 9 (by decide), bits 8 (by decide), bits 7 (by decide), bits 6 (by decide)]
  have fields :
      let t := aRecordTail (.fpPair (pairWidth k)) r
      let x := r.extractLsb' 32 4
      t.getLsbD 9 = (x == 1 || x == 3) ∧ t.getLsbD 8 = (x == 2 || x == 3) ∧
      t.getLsbD 7 = (x == 8 || x == 9) ∧ t.getLsbD 6 = (x == 8) := by
    simp only [aRecordTail, fpLoadAttributes, BitVec.getLsbD_append]
    bv_decide
  obtain ⟨spec, advanced, check, clear⟩ := fields
  rw [spec, advanced, check, clear]

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem pairSelected (k : Kind) (s : SlotInput) (legal : legalFpPair k s) :
    let wire := pairWire k s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ recordPair wire = expectedPair k (raw s) ∧ fpModes wire = sdModes (raw s) := by
  dsimp
  have bound := pairDecoder k s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  exact ⟨pairRecord _ _ _ _, pairModes _ _ _ _⟩

end TcgMemory.Encoded

namespace TcgMemory.FpPairLoadPublication

open ScalarPublication
open FpLoadPublication (Flags)
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

def samePartition (l : Pair) : Bool :=
  decide (l.scalar.target.val < 32) == decide (l.second.val < 32)

def cSameParity (l : Pair) : Bool :=
  let a : BitVec 7 := BitVec.ofNat 7 l.scalar.target.val
  let b : BitVec 7 := BitVec.ofNat 7 l.second.val
  ((a ^^^ b) &&& 1) == 0

def sameParity (l : Pair) : Bool :=
  let a : BitVec 7 := BitVec.ofNat 7 l.scalar.target.val
  let b : BitVec 7 := BitVec.ofNat 7 l.second.val
  a.getLsbD 0 == b.getLsbD 0

theorem sameParityMatches (l : Pair) : cSameParity l = sameParity l := by
  simp only [cSameParity, sameParity]
  generalize BitVec.ofNat 7 l.scalar.target.val = a
  generalize BitVec.ofNat 7 l.second.val = b
  bv_decide

def cReject (l : Pair) : Bool :=
  l.scalar.target.val ≤ 1 || l.second.val ≤ 1 || (samePartition l && cSameParity l)

def reject (l : Pair) : Bool :=
  l.scalar.target.val < 2 || l.second.val < 2 || (samePartition l && sameParity l)

theorem rejectMatches (l : Pair) : cReject l = reject l := by
  have a : (l.scalar.target.val ≤ 1) = (l.scalar.target.val < 2) := by
    apply propext
    omega
  have b : (l.second.val ≤ 1) = (l.second.val < 2) := by
    apply propext
    omega
  simp only [cReject, reject, a, b, sameParityMatches]

-- The load is INDEX_op_ld8u of CPUIA64State.cfm_rrb_fr, followed
-- by the selected I32 normalization of ANDI 1 and INDEX_op_brcond.
def parityMask (extract : Bool) : Op :=
  if extract then .extractParityI32 0 1 else .andParityI32 1

def cParityMask (extract : Bool) : Op :=
  let mask : BitVec 32 := 1
  if (mask &&& (mask + 1) == 0) && extract then .extractParityI32 0 1
  else .andParityI32 mask

theorem parityMaskMatches (extract : Bool) : cParityMask extract = parityMask extract := by
  cases extract <;> rfl

def guardedBanks (mask : Op) (l : Pair) (nonzero : Bool) (fault : List Op) : List Op :=
  if samePartition l then []
  else [.ldParity8uI32, mask, .brcondParityI32 nonzero 0] ++ fault ++ [.labelParity]

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind) (i : Pair)
    (f : Flags) (o : Options) (cache : FrameCache) : Bool × List Op :=
  let l := i.scalar
  let known := o.fp.fill.scalar.knownPredicate
  let base := if updated l.update then
    (cFrame host abi (site + 2) p l.base .frameBase (known == some true) cache).1 else []
  let fault := localOps (cIllegal host abi site p)
  let dynamic := guardedBanks (cParityMask o.extractParity) i (cSameParity i) (localOps (cIllegal host abi (site + 1) p))
  let body := dynamic ++ localOps base ++ cBody host abi (site + 3) p k i f o
  FpStorePublication.qualifyPlacement FpLoadPublication.Op.scalar l.qp known (cReject i) fault body

def issueIR (abi : Abi) (site : Nat) (p : Position) (k : Kind) (i : Pair)
    (f : Flags) (o : Options) (cache : FrameCache) : Bool × List Op :=
  let l := i.scalar
  let known := o.fp.fill.scalar.knownPredicate
  let base := if updated l.update then
    (frame abi (site + 2) p l.base .frameBase (known == some true) cache).1 else []
  let fault := localOps (illegal abi site p)
  let dynamic := guardedBanks (parityMask o.extractParity) i (sameParity i) (localOps (illegal abi (site + 1) p))
  let body := dynamic ++ localOps base ++ bodyIR abi (site + 3) p k i f o
  FpStorePublication.qualifyPlacement FpLoadPublication.Op.scalar l.qp known (reject i) fault body

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind) (i : Pair)
    (f : Flags) (o : Options) (cache : FrameCache) :
    cIssue host abi site p k i f o cache = issueIR abi site p k i f o cache := by
  simp only [cIssue, issueIR, sameParityMatches, parityMaskMatches, rejectMatches, frameMatches, illegalMatches, bodyMatches]

def options (s : Encoded.SlotInput) (c : IA64Add.Context) (z o : Word) (opts : Options) : Options :=
  {opts with fp := FpLoadPublication.options s c z o opts.fp}

open FpLoadPublication (SlotOp)

def cFpPairSlot (host : Host) (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : Option (List SlotOp) :=
  let wire := Encoded.pairWire k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let l := Encoded.recordPair wire
    let f := Encoded.fpModes wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) k l f (options s c z o opts) cache
    let post := if body.1 then IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext else []
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.2.map .body ++ post.map .control)
  else none

def fpPairSlotIR (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput) (state : IA64Slot.State)
    (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : List SlotOp :=
  let l := Encoded.expectedPair k (Encoded.raw s)
  let f := Encoded.sdModes (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) k l f (options s c z o opts) cache
  let post := if body.1 then IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext else []
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.2.map .body ++ post.map .control

theorem wholeFpPair (k : Kind) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word)
    (legal : Encoded.legalFpPair k s) (_abi64 : abi.pointer64 = true) :
    cFpPairSlot host abi site k s state ctx ri z o opts cache tb pcNext =
      some (fpPairSlotIR abi site k s state ctx ri z o opts cache tb pcNext) := by
  obtain ⟨selected, params, flags⟩ := Encoded.pairSelected k s legal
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
  simp only [cFpPairSlot, fpPairSlotIR, selected, if_true, params, flags, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev ldfpsPublication := wholeFpPair .single
abbrev ldfpdPublication := wholeFpPair .double
abbrev ldfp8Publication := wholeFpPair .significand

end TcgMemory.FpPairLoadPublication
