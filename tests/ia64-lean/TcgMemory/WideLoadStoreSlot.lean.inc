/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.WideLoadStorePublication

open ScalarPublication
open IA64HelperEmitters (Host Metadata)
open IA64GenericTail (Abi Operand Ref Operation)

structure Params where
  qp : Pred
  target : Reg
  source : Reg
  base : Reg
  isLoad : Bool
  ordered : Bool

structure Options where
  scalar : LoadOptions
  directI128 : Bool
  montecito : Bool
  extractAlign16 : Bool

inductive Op where
  | localOp (op : LoadOp)
  | store (op : StoreOp)
  | probe (baseValue : Reg64) (op : ProbeOp)
  | wide (baseValue : Reg64) (op : WideNative.Op)
  | moveToPair (lane : WideNative.Lane) (source : Ref)
  | extractToGr (reg : Reg) (lane : WideNative.Lane)
  | extractToTemp (lane : WideNative.Lane)
  | extractToAr (lane : WideNative.Lane)
  | helper (op : Operation)
  deriving DecidableEq

def locals (ops : List LoadOp) : List Op := ops.map .localOp

def addr (p : Params) : Ref := if p.base = 0 then .i64 0 else .gr p.base

def src (p : Params) : Ref := if p.source = 0 then .i64 0 else .gr p.source

def arHigh : Ref := .atomicOperand 59

def word (r : Ref) : Operand := ⟨.i64, r⟩

def env : Operand := ⟨.ptr, .env⟩

def immediate (n : BitVec 32) : Operand := ⟨.i32, .i32 n⟩

def descriptor (p : Params) : BitVec 32 := if p.isLoad then 0 else 1

def montecitoArgs (p : Params) : List Operand := [env, word (addr p), immediate (descriptor p)]

def readARArgs : List Operand := [env, immediate 25]

def writeARArgs : List Operand := [env, immediate 25, word arHigh]

def guardInfo : Metadata :=
  IA64HelperEmitters.expectedMetadata ⟨"check_montecito_16byte_access", .noResult, [.env, .i64, .i32], 2⟩

def readInfo := IA64HelperEmitters.expectedMetadata ⟨"read_ar", .i64, [.env, .i32], 1⟩
def writeInfo := IA64HelperEmitters.expectedMetadata ⟨"write_ar", .noResult, [.env, .i32, .i64], 0⟩

def caps (o : Options) : WideNative.Caps := ⟨o.directI128, o.scalar.plumbing⟩

def nativeProbe (emit : Assist → List Operation) (p : Params) (o : Options) : List Op :=
  let n := o.scalar.native
  if n.virtualAddress && n.merced then
    let ops := probePreludeBytes 16 n.caps ++
      ((emit (.mercedTouch (addr p) 16)).map ProbeOp.helper) ++ [.setLabel .done]
    ops.map (.probe (grRef p.base))
  else []

def alignmentGuard (p : Params) (o : Options) : List LoadOp :=
  [if o.extractAlign16 then .extract (.masked .align) (grRef p.base) 0 4
    else .and (.masked .align) (grRef p.base) (.imm 15),
   .brcondEq (.masked .align) (.imm 0) .align]

def checks (publish : FaultKind → Nat → BitVec 32 → Word → List Operation) (site : Nat)
    (p : Position) (insn : Params) (o : Options) (access : Word) (alignInfo : BitVec 32) : List Op :=
  let debug := syncIP p ++ (publish .debug site 16 access).map LoadOp.check
  let d := o.scalar.debug
  let dbg := if d.dynamic then [.and (.masked .debug) .psr (.imm 0x1000000),
    .brcondEq (.masked .debug) (.imm 0) .debug] ++ debug ++ [.label .debug]
    else if d.enabled then debug else []
  locals (dbg ++ alignmentGuard insn o ++ syncIP p ++
    (publish .alignment (site + 1) alignInfo access).map LoadOp.check ++ [.label .align])

def endianWords (p : Params) (big : Bool) : List Op :=
  if p.isLoad then
    let a := if big then WideNative.Lane.low else WideNative.Lane.high
    let b := if big then WideNative.Lane.high else WideNative.Lane.low
    if big then [.extractToAr a, if p.target = 0 then .extractToTemp b else .extractToGr p.target b]
    else [if p.target = 0 then .extractToTemp b else .extractToGr p.target b, .extractToAr a]
  else if big then [.moveToPair .low arHigh, .moveToPair .high (src p)]
  else [.moveToPair .low (src p), .moveToPair .high arHigh]

def cBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (insn : Params) (o : Options) : List Op :=
  let ns := o.scalar
  let read := insn.isLoad
  let masks := if read then 1#64 <<< 34#64 else 1#64 <<< 33#64
  let fault := fun kind loc data access => cMemoryFault host abi loc kind (addr insn) data access (ipWithSlot p)
  let nats := if read then locals (cNatCheck host abi site p insn.base (ns.knownNaT insn.base))
    else
      let known := if insn.base = insn.source && ns.knownPredicate = some true then .clear else ns.knownNaT insn.source
      (cStoreNat host abi site p insn.base (ns.knownNaT insn.base) true ++
        cStoreNat host abi (site + 1) p insn.source known false).map .store
  let publish := IA64GenericTail.cAppendCall abi
  let montecito := if o.montecito then locals (syncIP p) ++
    (publish (site + 4) [] (montecitoArgs insn)
      (IA64HelperEmitters.compiled_check_montecito_16byte_access host).metadata).map Op.helper else []
  let cast := endianWords insn ns.plumbing.guestBig
  let probe := nativeProbe (cAssist host abi (site + 6)) insn o
  let mem := (WideNative.cMemory abi (site + 7) read (addr insn) (caps o)).map (.wide (grRef insn.base))
  let rs := (explicitMB (if insn.ordered then (if read then 0x15 else 0x2c) else 0)).map
    (fun op => Op.wide (grRef insn.base) (.ordering op))
  nats ++ checks fault (site + 2) p insn o masks ((5#32 <<< 16) ||| 0x1010) ++ montecito ++
  if read then probe ++ mem ++ cast ++ rs ++ locals (clearNat ns insn.target
      (if insn.target = insn.base && ns.knownPredicate = some true then .clear else ns.knownNaT insn.target)) ++
      (publish (site + 9) [] writeARArgs (IA64HelperEmitters.compiled_write_ar host).metadata).map .helper
  else rs ++
    (publish (site + 5) [word arHigh] readARArgs (IA64HelperEmitters.compiled_read_ar host).metadata).map .helper ++
    cast ++ probe ++ (if ns.native.fullAlat then (cAssist host abi (site + 8) .alatBegin).map .helper else []) ++ mem ++
    if ns.native.fullAlat then (cAssist host abi (site + 9) (.alatEnd (addr insn) 16)).map .helper else []

def bodyIR (abi : Abi) (site : Nat) (p : Position) (insn : Params) (o : Options) : List Op :=
  let ns := o.scalar
  let read := insn.isLoad
  let access := if read then 0x400000000 else 0x200000000
  let fault := fun kind loc data flags => expectedMemoryFault abi loc kind (addr insn) data flags (ipWithSlot p)
  let nats := if read then locals (natCheck abi site p insn.base (ns.knownNaT insn.base))
    else
      let known := if insn.base = insn.source && ns.knownPredicate = some true then .clear else ns.knownNaT insn.source
      (storeNat abi site p insn.base (ns.knownNaT insn.base) true ++
        storeNat abi (site + 1) p insn.source known false).map .store
  let publish := IA64GenericTail.appendCall abi
  let montecito := if o.montecito then locals (syncIP p) ++
    (publish (site + 4) [] (montecitoArgs insn) guardInfo).map Op.helper else []
  let cast := endianWords insn ns.plumbing.guestBig
  let probe := nativeProbe (expectedAssist abi (site + 6)) insn o
  let mem := (WideNative.memoryIR abi (site + 7) read (addr insn) (caps o)).map (.wide (grRef insn.base))
  let rs := if insn.ordered then [.wide (grRef insn.base) (.ordering (.mb 0 (if read then 0x15 else 0x2c)))] else []
  nats ++ checks fault (site + 2) p insn o access 0x51010 ++ montecito ++
  if read then probe ++ mem ++ cast ++ rs ++ locals (clearNat ns insn.target
      (if insn.target = insn.base && ns.knownPredicate = some true then .clear else ns.knownNaT insn.target)) ++
      (publish (site + 9) [] writeARArgs writeInfo).map .helper
  else rs ++ (publish (site + 5) [word arHigh] readARArgs readInfo).map .helper ++
    cast ++ probe ++ (if ns.native.fullAlat then (expectedAssist abi (site + 8) .alatBegin).map .helper else []) ++ mem ++
    if ns.native.fullAlat then (expectedAssist abi (site + 9) (.alatEnd (addr insn) 16)).map .helper else []

theorem bodyMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (insn : Params) (o : Options) :
    cBody host abi site p insn o = bodyIR abi site p insn o := by
  have calls : IA64GenericTail.cAppendCall abi = IA64GenericTail.appendCall abi := by
    funext t outs args info
    exact IA64GenericTail.callPublication _ _ _ _ _
  have faults : (fun kind loc data access =>
      cMemoryFault host abi loc kind (addr insn) data access (ipWithSlot p)) =
      (fun kind loc data access => expectedMemoryFault abi loc kind (addr insn) data access (ipWithSlot p)) := by
    funext kind loc data access
    exact memoryFaultTyped _ _ _ _ _ _ _ _
  have probe : cAssist host abi (site + 6) = expectedAssist abi (site + 6) :=
    funext (assistTyped host abi (site + 6))
  cases host <;> cases reads : insn.isLoad <;> cases order : insn.ordered <;>
    simp only [cBody, bodyIR, calls, faults, probe, natCheckMatches, storeNatMatches,
      assistTyped, WideNative.memoryMatches, reads, order, if_true, Bool.false_eq_true, if_false,
      explicitMB] <;> rfl

end TcgMemory.WideLoadStorePublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation
open WideLoadStorePublication (Params)

def wideForm (load : Bool) : Form := if load then .wideLoad else .wideStore

def wideWire (load : Bool) := if load then bundleLD16 else bundleST16

def wideLegal (load : Bool) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (wideForm load) s.low s.high s.index

theorem wideDecoder (load : Bool) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (wideForm load) (wideWire load) := by
  cases load
  · exact ST16_withFeature.1
  · exact LD16_withFeature.1

def decodeWide (load : Bool) (wire : Observation) : Params :=
  let f := recordFields wire
  ⟨predValue f.qp, regValue f.r1, regValue f.r2, regValue f.r3, load, if load then f.acquire else f.release⟩

def expectedWide (load : Bool) (r : Slot) : Params :=
  ⟨predValue (r.extractLsb' 0 6), if load then regValue (r.extractLsb' 6 7) else 0,
    if load then 0 else regValue (r.extractLsb' 13 7), regValue (r.extractLsb' 20 7),
    load, r.extractLsb' 30 6 == (if load then 44 else 52)⟩

private theorem acquireWide (r : Slot) :
    (aRecordTail .wideLoad r).getLsbD 14 = (r.extractLsb' 30 6 == 44) := by
  dsimp only [aRecordTail, memAcquire, BitVec.getLsbD_append]
  bv_decide

private theorem releaseWide (r : Slot) :
    (aRecordTail .wideStore r).getLsbD 13 = (r.extractLsb' 30 6 == 52) := by
  dsimp only [aRecordTail, memRelease, BitVec.getLsbD_append]
  bv_decide

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
private theorem wideFields (load : Bool) (r : Slot) (ip : Word) (ix : BitVec 8) :
    decodeWide load (aRecord (wideForm load) mUnit r ip ix) = expectedWide load r := by
  unfold decodeWide expectedWide
  rw [recordProjection]
  have qp : (aQualifier (wideForm load) r).extractLsb' 0 6 = r.extractLsb' 0 6 := by
    cases load <;> exact qpField _
  have dest : (aR1 (wideForm load) r).extractLsb' 0 7 = (if load then r.extractLsb' 6 7 else 0) := by
    cases load
    · rfl
    · exact grField _
  have source : (aR2 (wideForm load) r).extractLsb' 0 7 = (if load then 0 else r.extractLsb' 13 7) := by
    cases load
    · exact grField _
    · rfl
  have base : (aR3 (wideForm load) r).extractLsb' 0 7 = r.extractLsb' 20 7 := by
    cases load <;> exact grField _
  rw [qp, dest, source, base]
  cases load
  · change (⟨_, _, _, _, _, (aRecordTail .wideStore r).getLsbD 13⟩ : Params) = _
    rw [releaseWide]
    rfl
  · change (⟨_, _, _, _, _, (aRecordTail .wideLoad r).getLsbD 14⟩ : Params) = _
    rw [acquireWide]
    rfl

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem wideSelected (load : Bool) (s : SlotInput) (legal : wideLegal load s) :
    let wire := wideWire load s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ decodeWide load wire = expectedWide load (raw s) := by
  dsimp
  have bound := wideDecoder load s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := by cases load <;> exact u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  exact wideFields _ _ _ _

end TcgMemory.Encoded

namespace TcgMemory.WideLoadStorePublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

def gate (qp : Pred) (known : Option Bool) (enabled : Bool)
    (fault body : List Op) : Bool × List Op :=
  if known = some false then (true, [])
  else
    let path := if enabled then body else fault
    if hasDynamicPredicate qp known then
      (true, locals [.brcondEq (.predicate qp) (.imm 0) .predicate] ++ path ++ locals [.label .predicate])
    else (enabled, path)

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (i : Params)
    (o : Options) (cache : FrameCache) (cpuid4 : Word) : Bool × List Op :=
  let known := o.scalar.knownPredicate
  let frameOps := if i.isLoad then
    (cFrame host abi site p i.target .frameDest (known == some true) cache).1 else []
  let body := locals frameOps ++ cBody host abi (site + 1) p i o
  gate i.qp known ((cpuid4 &&& 4) != 0) (locals (cIllegal host abi site p)) body

def issueIR (abi : Abi) (site : Nat) (p : Position) (i : Params)
    (o : Options) (cache : FrameCache) (cpuid4 : Word) : Bool × List Op :=
  let known := o.scalar.knownPredicate
  let frameOps := if i.isLoad then
    (frame abi site p i.target .frameDest (known == some true) cache).1 else []
  let body := locals frameOps ++ bodyIR abi (site + 1) p i o
  gate i.qp known (cpuid4.getLsbD 2) (locals (illegal abi site p)) body

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (i : Params) (o : Options) (cache : FrameCache) (cpuid4 : Word) :
    cIssue host abi site p i o cache cpuid4 = issueIR abi site p i o cache cpuid4 := by
  have ao : ((cpuid4 &&& 4) != 0) = cpuid4.getLsbD 2 := by bv_decide
  simp only [cIssue, issueIR, ao, frameMatches, bodyMatches, illegalMatches]

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | body (op : Op)
  deriving DecidableEq

def options (s : Encoded.SlotInput) (c : IA64Add.Context) (z o : Word) (opts : Options) : Options :=
  {opts with scalar := AlatLoadPublication.options s c z o opts.scalar}

def cWideSlot (host : Host) (abi : Abi) (site : Nat) (load : Bool) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext cpuid4 : Word) : Option (List SlotOp) :=
  let wire := Encoded.wideWire load s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let i := Encoded.decodeWide load wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) i (options s c z o opts) cache cpuid4
    let post := if body.1 then IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext else []
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.2.map .body ++
      post.map .control)
  else none

def wideSlot (abi : Abi) (site : Nat) (load : Bool) (s : Encoded.SlotInput) (state : IA64Slot.State)
    (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext cpuid4 : Word) : List SlotOp :=
  let i := Encoded.expectedWide load (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) i (options s c z o opts) cache cpuid4
  let post := if body.1 then IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext else []
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.2.map .body ++
    post.map .control

theorem wholeWide (load : Bool) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext cpuid4 : Word)
    (legal : Encoded.wideLegal load s) (_abi64 : abi.pointer64 = true) :
    cWideSlot host abi site load s state ctx ri z o opts cache tb pcNext cpuid4 =
      some (wideSlot abi site load s state ctx ri z o opts cache tb pcNext cpuid4) := by
  obtain ⟨selected, params⟩ := Encoded.wideSelected load s legal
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
  simp only [cWideSlot, wideSlot, selected, if_true, params, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev ld16Publication := wholeWide true
abbrev st16Publication := wholeWide false

end TcgMemory.WideLoadStorePublication
