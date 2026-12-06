/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.SpillFillPublication

open ScalarPublication
open IA64HelperEmitters (Host Metadata)
open IA64GenericTail (Abi Operation)

inductive Op where
  | frameOp (op : LoadOp)
  | store (op : StoreOp)
  | loadUnat (ar : Nat)
  | shiftUnatByIndex
  | extractUnatBit
  | andUnatBit (mask : Word)
  | movSpillEqI64 (nat source : Reg64)
  | call (op : Operation)
  deriving DecidableEq

def locals (ops : List LoadOp) : List Op := ops.map .frameOp

def fillNat (l : Load) (o : LoadOptions) (extractIndex : Bool) : List Op :=
  [.loadUnat 36] ++ locals [.shr .result .address 3,
    if extractIndex then .extract .result .result 0 6 else .and .result .result (.imm 63)] ++
    [.shiftUnatByIndex, if o.extractLowBit then .extractUnatBit else .andUnatBit 1] ++ locals (assignNat o l.target (afterBaseCheck o l l.target))

def cFillBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : LoadOptions)
    (extractIndex : Bool) : List Op :=
  locals (snapshots o l) ++
  if l.target = 0 then locals (writeback o l (o.knownNaT l.base))
  else
    let n := o.native
    locals (cNatCheck host abi site p l.base (o.knownNaT l.base) ++
      cDataDebug host abi (site + 1) p .w8 o.debug ++ cAlignment host abi (site + 2) p .w8 o.extractNaturalMask ++
      decodeProbe l.target (cProbe host abi (site + 3) n.virtualAddress n.merced .w8 n.caps) ++
      memOps l.target (qemuLd .w8 o.plumbing)) ++
    fillNat l o extractIndex ++ locals (writeback o l (afterBaseCheck o l l.base))

def fillBody (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : LoadOptions)
    (extractIndex : Bool) : List Op :=
  locals (snapshots o l) ++
  if l.target = 0 then locals (writeback o l (o.knownNaT l.base))
  else
    let n := o.native
    locals (natCheck abi site p l.base (o.knownNaT l.base) ++
      dataDebug abi (site + 1) p .w8 o.debug ++ alignment abi (site + 2) p .w8 o.extractNaturalMask ++
      decodeProbe l.target (expectedProbe abi (site + 3) n.virtualAddress n.merced .w8 n.caps) ++
      memOps l.target (scalarPlan true .w8 o.plumbing)) ++
    fillNat l o extractIndex ++ locals (writeback o l (afterBaseCheck o l l.base))

theorem fillMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : LoadOptions) (extractIndex : Bool) :
    cFillBody host abi site p l o extractIndex = fillBody abi site p l o extractIndex := by
  simp only [cFillBody, fillBody, natCheckMatches, dataDebugMatches, alignmentMatches,
    probePublication, (genericPublication .w8 o.plumbing).1]

def spillInfo : Metadata :=
  IA64HelperEmitters.expectedMetadata ⟨"st_spill_unat", .noResult, [.env, .i32, .i64], 2⟩

def spillPayload (s : Store) : List IA64GenericTail.Operand :=
  [⟨.ptr, .env⟩, ⟨.i32, .i32 (BitVec.ofNat 32 s.source.val)⟩, ⟨.i64, .memoryAddress 0⟩]

theorem spillMetadata (host : Host) :
    (IA64HelperEmitters.compiled_st_spill_unat host).metadata = spillInfo := by cases host <;> decide

def spillValue (s : Store) (o : LoadOptions) : List Op :=
  let (ops, bit) := readNat o s.source .newNaT
  locals ops ++ [.movSpillEqI64 bit (grRef s.source)]

def cSpillBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (s : Store) (o : LoadOptions) :
    List Op :=
  locals [.mov .address (grRef s.base)] ++
  (cStoreNat host abi site p s.base (o.knownNaT s.base) true).map .store ++
  spillValue s o ++ (cStoreChecks host abi (site + 2) p .w8 o).map .store ++
  ((cProbe host abi (site + 4) o.native.virtualAddress o.native.merced .w8 o.native.caps).map
    (fun op => Op.store (.memory (.probe op)))) ++
  ((cAlatWrappedStore host abi (site + 5) o.native.fullAlat .w8 o.plumbing).map
    (fun op => Op.store (.memory (.access op)))) ++
  ((IA64GenericTail.cAppendCall abi (site + 6) [] (spillPayload s)
    (IA64HelperEmitters.compiled_st_spill_unat host).metadata).map .call) ++
  (storeWriteback s o).map .store

def spillBody (abi : Abi) (site : Nat) (p : Position) (s : Store) (o : LoadOptions) : List Op :=
  locals [.mov .address (grRef s.base)] ++
  (storeNat abi site p s.base (o.knownNaT s.base) true).map .store ++
  spillValue s o ++ (storeChecks abi (site + 2) p .w8 o).map .store ++
  ((expectedProbe abi (site + 4) o.native.virtualAddress o.native.merced .w8 o.native.caps).map
    (fun op => Op.store (.memory (.probe op)))) ++
  ((alatWrappedStore abi (site + 5) o.native.fullAlat .w8 o.plumbing).map
    (fun op => Op.store (.memory (.access op)))) ++
  ((IA64GenericTail.appendCall abi (site + 6) [] (spillPayload s) spillInfo).map .call) ++
  (storeWriteback s o).map .store

theorem spillMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (s : Store)
    (o : LoadOptions) : cSpillBody host abi site p s o = spillBody abi site p s o := by
  simp only [cSpillBody, spillBody, storeNatMatches, storeChecksMatches, probePublication,
    alatStorePublication, IA64GenericTail.callPublication, spillMetadata]

end TcgMemory.SpillFillPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation

inductive SpillFillOpcode where
  | fill | spill
  deriving DecidableEq

def SpillFillOpcode.form : SpillFillOpcode → Form
  | .fill => .load 27 none none
  | .spill => .store 59 false

def spillFillWire : SpillFillOpcode → Word → Word → Word → BitVec 2 → Observation
  | .fill => bundleLD8FILL
  | .spill => bundleST8SPILL

theorem spillFillDecoder (k : SpillFillOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit k.form (spillFillWire k) := by
  cases k
  case fill => exact LD8FILL_complete
  case spill => exact ST8SPILL_complete

def legalSpillFill (k : SpillFillOpcode) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit k.form s.low s.high s.index

def recordSpill (wire : Observation) : Store :=
  let f := recordFields wire
  ⟨predValue f.qp, regValue f.r2, regValue f.r3, .w8, false, storeUpdate (recordUpdate wire)⟩

def expectedSpill (r : Slot) : Store :=
  ⟨predValue (r.extractLsb' 0 6), regValue (r.extractLsb' 13 7), regValue (r.extractLsb' 20 7),
    .w8, false, if r.extractLsb' 37 4 == 5 then some (sdIncrement .st8 r) else none⟩

private theorem spillFlags (r : Slot) :
    let tail := aRecordTail (.store 59 false) r
    tail.getLsbD 16 = false ∧ tail.getLsbD 15 = (r.extractLsb' 37 4 == 5) := by
  simp only [aRecordTail, updateByRegister, updateByImmediate, BitVec.getLsbD_append]
  generalize aImm (.store 59 false) r = addend
  bv_decide

set_option exponentiation.threshold 1024 in
set_option maxHeartbeats 3000000 in
private theorem spillRecord (r : Slot) (ip : Word) (index : BitVec 8) :
    recordSpill (aRecord (.store 59 false) mUnit r ip index) = expectedSpill r := by
  have ⟨reg, imm⟩ := spillFlags r
  have qp : (aQualifier (.store 59 false) r).extractLsb' 0 6 = r.extractLsb' 0 6 := qpField _
  have src : (aR2 (.store 59 false) r).extractLsb' 0 7 = r.extractLsb' 13 7 := grField _
  have base : (aR3 (.store 59 false) r).extractLsb' 0 7 = r.extractLsb' 20 7 := grField _
  unfold recordSpill expectedSpill recordUpdate
  rw [recordProjection, qp, src, base, recordLowBit _ _ _ _ 16 (by decide),
    recordLowBit _ _ _ _ 15 (by decide), reg, imm]
  simp only [Bool.false_eq_true, if_false]
  by_cases inc : (r.extractLsb' 37 4 == 5) = true
  · have major := beq_iff_eq.mp inc
    rw [if_pos inc, if_pos inc, recordImmediate, storeTailImmediate]
    simp only [aImm, major, if_true, storeUpdate, sdIncrement, isStore, imm9]
  · rw [if_neg inc, if_neg inc]
    rfl

def spillFillRecord (k : SpillFillOpcode) (wire : Observation) : Load ⊕ Store :=
  match k with
  | .fill => .inl (recordLoadVariant .w8 wire)
  | .spill => .inr (recordSpill wire)

def expectedSpillFill (k : SpillFillOpcode) (r : Slot) : Load ⊕ Store :=
  match k with
  | .fill => .inl (expectedLoadVariant .w8 none r)
  | .spill => .inr (expectedSpill r)

set_option exponentiation.threshold 1024 in
set_option maxHeartbeats 3000000 in
theorem spillFillSelected (k : SpillFillOpcode) (s : SlotInput) (legal : legalSpillFill k s) :
    let wire := spillFillWire k s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ spillFillRecord k wire = expectedSpillFill k (raw s) := by
  dsimp
  have bound := spillFillDecoder k s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := by cases k <;> exact u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  cases k
  · exact congrArg Sum.inl (loadVariantRecord .w8 27 none _ _ _)
  · exact congrArg Sum.inr (spillRecord _ _ _)

end TcgMemory.Encoded

namespace TcgMemory.SpillFillPublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

def qualifyStore (body : List Op) (base : List LoadOp) (s : Store) (known : Option Bool) :
    Bool × List Op :=
  if known = some false then (true, [])
  else if hasDynamicPredicate s.qp known then
    (true, locals ([.brcondEq (.predicate s.qp) (.imm 0) .predicate] ++ base) ++
      body ++ locals [.label .predicate])
  else (true, locals base ++ body)

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (params : Load ⊕ Store)
    (o : LoadOptions) (cache : FrameCache) (extractIndex : Bool) : Bool × List Op :=
  let commit := o.knownPredicate == some true
  match params with
  | .inl l =>
    let (dest, cache) := cFrame host abi site p l.target .frameDest commit cache
    let base := if updated l.update then (cFrame host abi (site + 1) p l.base .frameBase commit cache).1 else []
    AlatLoadPublication.qualifyLoad Op.frameOp l o.knownPredicate dest base
      (locals (cIllegal host abi (site + 2) p)) (cFillBody host abi (site + 3) p l o extractIndex)
  | .inr s =>
    let base := if s.update.isSome then (cFrame host abi site p s.base .frameBase commit cache).1 else []
    qualifyStore (cSpillBody host abi (site + 1) p s o) base s o.knownPredicate

def issueIR (abi : Abi) (site : Nat) (p : Position) (params : Load ⊕ Store)
    (o : LoadOptions) (cache : FrameCache) (extractIndex : Bool) : Bool × List Op :=
  let commit := o.knownPredicate == some true
  match params with
  | .inl l =>
    let (dest, cache) := frame abi site p l.target .frameDest commit cache
    let base := if updated l.update then (frame abi (site + 1) p l.base .frameBase commit cache).1 else []
    AlatLoadPublication.qualifyLoad Op.frameOp l o.knownPredicate dest base
      (locals (illegal abi (site + 2) p)) (fillBody abi (site + 3) p l o extractIndex)
  | .inr s =>
    let base := if s.update.isSome then (frame abi site p s.base .frameBase commit cache).1 else []
    qualifyStore (spillBody abi (site + 1) p s o) base s o.knownPredicate

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (params : Load ⊕ Store)
    (o : LoadOptions) (cache : FrameCache) (extractIndex : Bool) :
    cIssue host abi site p params o cache extractIndex = issueIR abi site p params o cache extractIndex := by
  cases params <;> simp only [cIssue, issueIR, frameMatches, illegalMatches, fillMatches, spillMatches]

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | operation (op : Op)
  deriving DecidableEq

def cSpillFillSlot (host : Host) (abi : Abi) (site : Nat) (k : Encoded.SpillFillOpcode) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word) (extractIndex : Bool) :
    Option (List SlotOp) :=
  let wire := Encoded.spillFillWire k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let operands := Encoded.spillFillRecord k wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) operands
      (AlatLoadPublication.options s c z o opts) cache extractIndex
    let post := if body.1 then IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext else []
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.2.map .operation ++
      post.map .control)
  else none

def spillFillSlot (abi : Abi) (site : Nat) (k : Encoded.SpillFillOpcode) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word) (extractIndex : Bool) :
    List SlotOp :=
  let operands := Encoded.expectedSpillFill k (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) operands
    (AlatLoadPublication.options s c z o opts) cache extractIndex
  let post := if body.1 then IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext else []
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.2.map .operation ++
    post.map .control

theorem wholeSpillFill (k : Encoded.SpillFillOpcode) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : LoadOptions) (cache : FrameCache) (tb : TbContext) (pcNext : Word)
    (extractIndex : Bool) (legal : Encoded.legalSpillFill k s) :
    cSpillFillSlot host abi site k s state ctx ri z o opts cache tb pcNext extractIndex =
      some (spillFillSlot abi site k s state ctx ri z o opts cache tb pcNext extractIndex) := by
  obtain ⟨selected, operands⟩ := Encoded.spillFillSelected k s legal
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
  simp only [cSpillFillSlot, spillFillSlot, selected, if_true, operands, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev ld8fillPublication := wholeSpillFill .fill
abbrev st8spillPublication := wholeSpillFill .spill

end TcgMemory.SpillFillPublication
