/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.FpLoadFillPublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi Operation Operand cAppendCall appendCall cEmitHelper emitHelper)

structure Options where
  scalar : LoadOptions
  enabledBanks : BitVec 2
  rotationSynced : Bool
  extractAlign16 : Bool

abbrev Op := FpStorePublication.Op

def alignOpts (o : Options) : FpStorePublication.Options :=
  ⟨o.scalar, o.enabledBanks, o.rotationSynced, .unknown, o.extractAlign16⟩

def fillArgs (l : Load) : List Operand :=
  [⟨.ptr, .env⟩, ⟨.i32, .i32 (BitVec.ofNat 32 l.target.val)⟩, ⟨.i64, .memoryAddress 0⟩]

def cBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : Options) : List Op :=
  let n := o.scalar
  let rot := FpStorePublication.cPublish host abi site .rotate [] [⟨.ptr, .env⟩]
  let disabled := cEmitHelper host abi (site + 1) (.raiseException 31 p.address 0 (slotArgument p))
  let fault := fun kind id bytes =>
    cMemoryFault host abi id kind (.memoryAddress 0) bytes (1#64 <<< 34#64) (ipWithSlot p)
  FpStorePublication.admission rot disabled p l.target o.enabledBanks o.rotationSynced 0x400000000 ++
    FpStorePublication.locals (snapshots n l ++ cNatCheck host abi (site + 2) p l.base (n.knownNaT l.base)) ++
    FpStorePublication.alignmentOps (fault .debug)
      (fault .alignment (site + 4) (FpStorePublication.alignmentDescriptor .spill))
      p .spill .address (alignOpts o) (site + 3) ++
    (cAppendCall abi (site + 5) [] (fillArgs l) (IA64HelperEmitters.compiled_ldf_fill host).metadata).map
      FpStorePublication.Op.call ++
    FpStorePublication.locals (writeback n l (afterBaseCheck n l l.base))

def fillInfo : IA64HelperEmitters.Metadata :=
  IA64HelperEmitters.expectedMetadata ⟨"ldf_fill", .noResult, [.env, .i32, .i64], 0⟩

def bodyIR (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : Options) : List Op :=
  let n := o.scalar
  let rot := FpStorePublication.publish abi site .rotate [] [⟨.ptr, .env⟩]
  let disabled := emitHelper abi (site + 1) (.raiseException 31 p.address 0 (slotArgument p))
  let fault := fun kind id bytes =>
    expectedMemoryFault abi id kind (.memoryAddress 0) bytes 0x400000000 (ipWithSlot p)
  FpStorePublication.admission rot disabled p l.target o.enabledBanks o.rotationSynced 0x400000000 ++
    FpStorePublication.locals (snapshots n l ++ natCheck abi (site + 2) p l.base (n.knownNaT l.base)) ++
    FpStorePublication.alignmentOps (fault .debug) (fault .alignment (site + 4) 0x41010)
      p .spill .address (alignOpts o) (site + 3) ++
    (appendCall abi (site + 5) [] (fillArgs l) fillInfo).map FpStorePublication.Op.call ++
    FpStorePublication.locals (writeback n l (afterBaseCheck n l l.base))

theorem bodyMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : Options) :
    cBody host abi site p l o = bodyIR abi site p l o := by
  have debugCalls : (fun loc value => cMemoryFault host abi loc .debug (.memoryAddress 0)
      value (1#64 <<< 34#64) (ipWithSlot p)) = (fun loc value =>
        expectedMemoryFault abi loc .debug (.memoryAddress 0) value 0x400000000 (ipWithSlot p)) := by
    funext loc value
    exact memoryFaultTyped _ _ _ _ _ _ _ _
  simp only [cBody, bodyIR, FpStorePublication.callsMatch, IA64GenericTail.helperPublication,
    IA64GenericTail.callPublication, natCheckMatches, FpStorePublication.alignmentDescriptorMatches,
    FpStorePublication.referenceAlignment, memoryFaultTyped, debugCalls]
  cases host <;> rfl

end TcgMemory.FpLoadFillPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation

def legalFpFill (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.fpLoad 3 true)
    s.low s.high s.index

def expectedFpFill (r : Slot) : Load :=
  let update := if r.extractLsb' 37 4 == 6 && r.getLsbD 36 then .register (regValue (r.extractLsb' 13 7))
    else if r.extractLsb' 37 4 == 7 then .immediate (sdIncrement .ld1 r)
    else .none
  ⟨predValue (r.extractLsb' 0 6), regValue (r.extractLsb' 6 7),
    regValue (r.extractLsb' 20 7), .w8, false, update⟩

private theorem fpLoadUpdateFlags (formWidth : BitVec 2) (fill : Bool) (r : Slot) :
    let t := aRecordTail (.fpLoad formWidth fill) r
    t.getLsbD 16 = (r.extractLsb' 37 4 == 6 && r.getLsbD 36) ∧
    t.getLsbD 15 = (r.extractLsb' 37 4 == 7) ∧ t.getLsbD 14 = false := by
  simp only [aRecordTail, updateByRegister, updateByImmediate, memAcquire, BitVec.getLsbD_append]
  generalize aImm (.fpLoad formWidth fill) r = addend
  bv_decide

private theorem fpLoadImm (formWidth : BitVec 2) (fill : Bool) (r : Slot) :
    (aRecordTail (.fpLoad formWidth fill) r).extractLsb' 82 64 = aImm (.fpLoad formWidth fill) r := by
  dsimp only [aRecordTail]
  generalize aImm (.fpLoad formWidth fill) r = value
  bv_decide

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem fpLoadRecord (formWidth : BitVec 2) (fill : Bool) (r : Slot) (ip : Word) (index : BitVec 8) :
    recordLoadVariant .w8 (aRecord (.fpLoad formWidth fill) mUnit r ip index) = expectedFpFill r := by
  have ⟨reg, imm, acq⟩ := fpLoadUpdateFlags formWidth fill r
  have qp : (aQualifier (.fpLoad formWidth fill) r).extractLsb' 0 6 = r.extractLsb' 0 6 := qpField _
  have target : (aR1 (.fpLoad formWidth fill) r).extractLsb' 0 7 = r.extractLsb' 6 7 := grField _
  have base : (aR3 (.fpLoad formWidth fill) r).extractLsb' 0 7 = r.extractLsb' 20 7 := grField _
  unfold recordLoadVariant expectedFpFill
  rw [recordProjection, qp, target, base, acq]
  unfold recordUpdate
  rw [recordLowBit _ _ _ _ 16 (by decide), recordLowBit _ _ _ _ 15 (by decide), reg, imm]
  by_cases increment : (r.extractLsb' 37 4 == 6 && r.getLsbD 36) = true
  · have both : (r.extractLsb' 37 4 == 6) = true ∧ r.getLsbD 36 = true := by
      simpa only [Bool.and_eq_true] using increment
    have major := beq_iff_eq.mp both.1
    have rf := congrArg DecodedFields.r2 (recordProjection (.fpLoad formWidth fill) r ip index)
    change (aRecord (.fpLoad formWidth fill) mUnit r ip index).extractLsb' 202 7 =
      (aR2 (.fpLoad formWidth fill) r).extractLsb' 0 7 at rf
    have bit : r.extractLsb' 36 1 = 1 := by
      have hi := both.2
      bv_decide
    have extract : (aR2 (.fpLoad formWidth fill) r).extractLsb' 0 7 = r.extractLsb' 13 7 := by
      change (if r.extractLsb' 37 4 = 6 ∧ r.extractLsb' 36 1 = 1
              then FullDecodeSpec.reg r 13 7 else 0).extractLsb' 0 7 = r.extractLsb' 13 7
      rw [if_pos ⟨major, bit⟩]
      exact grField _
    rw [if_pos increment, if_pos increment, rf, extract]
  · rw [if_neg increment, if_neg increment]
    by_cases direct : (r.extractLsb' 37 4 == 7) = true
    · have major := beq_iff_eq.mp direct
      rw [if_pos direct, if_pos direct, recordImmediate, fpLoadImm]
      simp only [aImm, major, if_true, imm9, sdIncrement, isStore, Bool.false_eq_true, if_false]
    · rw [if_neg direct, if_neg direct]

private theorem fpFillOrdinaryMode (r : Slot) (ip : Word) (index : BitVec 8)
    (encoding : aEncoding (.fpLoad 3 true) r) :
    (aRecord (.fpLoad 3 true) mUnit r ip index).extractLsb' 6 4 = 0 := by
  have row : r.extractLsb' 32 4 = 6 := by
    exact encoding.2.2
  dsimp only [aRecord, aRecordTail, fpLoadAttributes]
  rw [row]
  bv_decide

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem fpFillSelected (s : SlotInput) (legal : legalFpFill s) :
    let wire := bundleLDF_FILL s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ recordLoadVariant .w8 wire = expectedFpFill (raw s) ∧
      wire.extractLsb' 6 4 = 0 := by
  dsimp
  have bound := LDF_FILL_complete s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  exact ⟨fpLoadRecord _ _ _ _ _, fpFillOrdinaryMode _ _ _ bits⟩

end TcgMemory.Encoded

namespace TcgMemory.FpLoadFillPublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)
open FullDecodeImplementation (bundleLDF_FILL)

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (l : Load)
    (o : Options) (cache : FrameCache) : Bool × List Op :=
  let known := o.scalar.knownPredicate
  let base := if updated l.update then
    (cFrame host abi site p l.base .frameBase (known == some true) cache).1 else []
  FpStorePublication.qualifyPlacement FpStorePublication.Op.scalar l.qp known (l.target.val ≤ 1)
    (FpStorePublication.locals (cIllegal host abi site p)) (FpStorePublication.locals base ++ cBody host abi (site + 1) p l o)

def issueIR (abi : Abi) (site : Nat) (p : Position) (l : Load)
    (o : Options) (cache : FrameCache) : Bool × List Op :=
  let known := o.scalar.knownPredicate
  let base := if updated l.update then
    (frame abi site p l.base .frameBase (known == some true) cache).1 else []
  FpStorePublication.qualifyPlacement FpStorePublication.Op.scalar l.qp known (l.target.val < 2)
    (FpStorePublication.locals (illegal abi site p)) (FpStorePublication.locals base ++ bodyIR abi (site + 1) p l o)

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (l : Load)
    (o : Options) (cache : FrameCache) :
    cIssue host abi site p l o cache = issueIR abi site p l o cache := by
  have reg : (l.target.val ≤ 1) = (l.target.val < 2) := by
    apply propext
    omega
  simp only [cIssue, issueIR, frameMatches, bodyMatches, illegalMatches, reg]

def options (s : Encoded.SlotInput) (c : IA64Add.Context) (z o : Word) (opts : Options) : Options :=
  {opts with scalar := AlatLoadPublication.options s c z o opts.scalar}

open FpStorePublication (SlotOp)

def cFillSlot (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : Option (List SlotOp) :=
  let wire := bundleLDF_FILL s.low s.high s.address s.index
  if wire.getLsbD 394 && wire.extractLsb' 6 4 == 0 then
    let params := Encoded.recordLoadVariant .w8 wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) params (options s c z o opts) cache
    let post := if body.1 then IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext else []
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.2.map .body ++ post.map .control)
  else none

def fillSlotIR (abi : Abi) (site : Nat) (s : Encoded.SlotInput) (state : IA64Slot.State)
    (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : List SlotOp :=
  let params := Encoded.expectedFpFill (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) params (options s c z o opts) cache
  let post := if body.1 then IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext else []
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.2.map .body ++ post.map .control

theorem fillSlotPublication (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word)
    (legal : Encoded.legalFpFill s) :
    cFillSlot host abi site s state ctx ri z o opts cache tb pcNext =
      some (fillSlotIR abi site s state ctx ri z o opts cache tb pcNext) := by
  obtain ⟨selected, params, ordinary⟩ := Encoded.fpFillSelected s legal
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
  simp only [cFillSlot, fillSlotIR, selected, ordinary, beq_self_eq_true, Bool.and_self, if_true, params, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

end TcgMemory.FpLoadFillPublication
