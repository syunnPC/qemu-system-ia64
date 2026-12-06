/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.FpStorePublication

open ScalarPublication
open IA64HelperEmitters (Host Metadata)
open IA64GenericTail (Abi Operation Operand Ref cEmitHelper emitHelper helperPublication)

inductive Kind where
  | extended | spill | single | double | significand
  deriving DecidableEq

inductive Call where
  | extended | spill | rotate | getf
  deriving DecidableEq

inductive Label where
  | bank | rotate | sourceNaT | debugWide | debugDone | align | formatSlow | formatDone
  | dataDebug (site : Nat)
  deriving DecidableEq

inductive Temp where
  | disabled | isr | rotation | materialized | natBit | alignment | debugMask | formatBit
  | dataDebug (site : Nat)
  deriving DecidableEq

inductive Format where
  | binary | nat | other | unknown
  deriving DecidableEq

inductive Op where
  | scalar (op : LoadOp)
  | store (op : StoreOp)
  | andPsr (dest : Temp) (mask : Word)
  | andBase (dest : Temp) (base : Reg64) (mask : Word)
  | extractBase (dest : Temp) (base : Reg64) (bits : Nat)
  | shrI64 (dest source : Temp) (shift : Nat)
  | orImm (dest source : Temp) (mask : Word)
  | storeIsrI64 (source : Temp)
  | loadRotation8uI32 (dest : Temp)
  | brcondEqualI32 (lhs rhs : Temp) (target : Label)
  | movFrNat (bank : Nat)
  | shiftFrNat (bank shift : Nat)
  | extractFrNatBit
  | maskFrNatBit (mask : Word)
  | orFrNatSig (bank : Nat)
  | orFrExtension (bank : Nat)
  | orFrOrigin (bank : Nat)
  | shiftTags (shift : Nat)
  | extractTagBit
  | maskTagBit (mask : Word)
  | brcondNonzeroI64 (source : Temp) (target : Label)
  | moveBitsImmediateI64 (value : Word)
  | moveFrBitsI64 (source : Reg)
  | memory (base : Reg64) (op : NativeOp)
  | brcondZeroI64 (source : Temp) (target : Label)
  | brcondLiteralZeroI64 (source : Word) (target : Label)
  | branch (target : Label)
  | label (target : Label)
  | call (op : Operation)
  deriving DecidableEq

structure Options where
  scalar : LoadOptions
  enabledBanks : BitVec 2
  rotationSynced : Bool
  sourceFormat : Format
  extractStoreAlign : Bool

def locals (ops : List LoadOp) : List Op := ops.map .scalar

def meta (host : Host) : Call → Metadata
  | .extended => (IA64HelperEmitters.compiled_stfe host).metadata
  | .spill => (IA64HelperEmitters.compiled_stf_spill host).metadata
  | .rotate => (IA64HelperEmitters.compiled_sync_rotating_fr host).metadata
  | .getf => (IA64HelperEmitters.compiled_getf host).metadata

def declaration : Call → IA64HelperEmitters.Declaration
  | .extended => ⟨"stfe", .noResult, [.env, .i64, .i32], 0⟩
  | .spill => ⟨"stf_spill", .noResult, [.env, .i64, .i32], 0⟩
  | .rotate => ⟨"sync_rotating_fr", .noResult, [.env], 0⟩
  | .getf => ⟨"getf", .i64, [.env, .i32, .i32], 6⟩

theorem metaMatches (host : Host) (k : Call) :
    meta host k = IA64HelperEmitters.expectedMetadata (declaration k) := by
  cases host <;> cases k <;> decide

abbrev Publish := Nat → Call → List Operand → List Operand → List Op

def cPublish (host : Host) (abi : Abi) : Publish := fun site k outputs inputs =>
  (IA64GenericTail.cAppendCall abi site outputs inputs (meta host k)).map .call

def publish (abi : Abi) : Publish := fun site k outputs inputs =>
  (IA64GenericTail.appendCall abi site outputs inputs (IA64HelperEmitters.expectedMetadata (declaration k))).map .call

theorem callsMatch (host : Host) (abi : Abi) : cPublish host abi = publish abi := by
  funext site k outputs inputs
  simp only [cPublish, publish, metaMatches, IA64GenericTail.callPublication]

def grSource (r : Reg) : Ref := if r = 0 then .i64 0 else .gr r

def callArgs (s : Store) : List Operand :=
  [⟨.ptr, .env⟩, ⟨.i64, grSource s.base⟩, ⟨.i32, .i32 (BitVec.ofNat 32 s.source.val)⟩]

def bank (r : Reg) : BitVec 2 := if r.val ≥ 32 then 2 else if r.val ≥ 2 then 1 else 0

def enabledMask (unchecked : BitVec 2) : Word :=
  (if unchecked.getLsbD 0 then 0x40000 else 0) ||| (if unchecked.getLsbD 1 then 0x80000 else 0)

def admissionBanks (rot : List Op) (fault : List Operation) (p : Position) (banks : BitVec 2)
    (enabledBanks : BitVec 2) (rotationSynced : Bool) (access : Word) : List Op :=
  let unchecked := banks &&& ~~~enabledBanks
  let check := if unchecked = 0 then [] else
    [.andPsr .disabled (enabledMask unchecked), .brcondZeroI64 .disabled .bank,
      .shrI64 .isr .disabled 18, .orImm .isr .isr access, .storeIsrI64 .isr,
      .scalar (.mov .ip (.imm p.address))] ++ fault.map .call ++ [.label .bank]
  let sync := if banks.getLsbD 1 && !rotationSynced then
    [.loadRotation8uI32 .rotation, .loadRotation8uI32 .materialized, .brcondEqualI32 .rotation .materialized .rotate] ++
      rot ++ [.label .rotate]
    else []
  check ++ sync

def admission (rot : List Op) (fault : List Operation) (p : Position) (reg : Reg)
    (enabledBanks : BitVec 2) (rotationSynced : Bool) (access : Word) : List Op :=
  admissionBanks rot fault p (bank reg) enabledBanks rotationSynced access

def fpNat (p : Position) (reg : Reg) (o : Options) (fault : List Operation) : List Op :=
  if reg.val ≤ 1 then []
  else
    (match o.sourceFormat with
      | .unknown =>
        [if reg.val % 64 = 0 then .movFrNat (reg.val / 64)
         else .shiftFrNat (reg.val / 64) (reg.val % 64),
         if o.scalar.extractLowBit then .extractFrNatBit else .maskFrNatBit 1,
         .brcondZeroI64 .natBit .sourceNaT]
      | .binary | .other => [.brcondLiteralZeroI64 0 .sourceNaT]
      | .nat => [.brcondLiteralZeroI64 1 .sourceNaT]) ++
    [.scalar (.mov .ip (.imm p.address))] ++ fault.map .call ++ [.label .sourceNaT]

def datum : Kind → BitVec 32
  | .extended => 10
  | .spill => 16
  | .single => 4
  | .double | .significand => 8

def naturalAlignment (k : Kind) : BitVec 32 := if k = .extended then 16 else datum k

def alignmentClass (k : Kind) : BitVec 32 := if k = .spill then 4 else 2

def alignmentDescriptor (k : Kind) : BitVec 32 :=
  (alignmentClass k <<< 16) ||| (naturalAlignment k <<< 8) ||| datum k

def referenceAlignment : Kind → BitVec 32
  | .extended => 0x2100a
  | .spill => 0x41010
  | .single => 0x20404
  | .double | .significand => 0x20808

theorem alignmentDescriptorMatches (k : Kind) : alignmentDescriptor k = referenceAlignment k := by
  cases k <;> rfl

def debug (call : Nat → BitVec 32 → List Operation) (site : Nat) (p : Position)
    (n : BitVec 32) (o : Options) : List Op :=
  let body := locals (syncIP p) ++ (call site n).map .call
  let cache := o.scalar.debug
  if cache.dynamic then
    [.andPsr (.dataDebug site) 0x1000000, .brcondZeroI64 (.dataDebug site) (.dataDebug site)] ++
      body ++ [.label (.dataDebug site)]
  else if cache.enabled then body else []

def alignmentOps (debugCall : Nat → BitVec 32 → List Operation) (alignCall : List Operation)
    (p : Position) (k : Kind) (base : Reg64) (o : Options) (site : Nat) : List Op :=
  let src := base
  let size := naturalAlignment k
  let mask := fun dst => if o.extractStoreAlign then Op.extractBase dst src size.toNat.log2
    else Op.andBase dst src ((size - 1).zeroExtend 64)
  let debugOps := if k = .extended then
    [mask .debugMask, .brcondZeroI64 .debugMask .debugWide] ++ debug debugCall site p 10 o ++
      [.branch .debugDone, .label .debugWide] ++ debug debugCall (site + 1) p 16 o ++ [.label .debugDone]
    else debug debugCall site p (datum k) o
  debugOps ++ [mask .alignment, .brcondZeroI64 .alignment .align] ++
    locals (syncIP p) ++ alignCall.map .call ++ [.label .align]

def writeback (s : Store) (o : Options) : List Op :=
  if s.base = 0 then []
  else
    match s.update with
    | none => []
    | some d =>
      locals ((if d = 0 then [] else [.add (.gr s.base) (.gr s.base) (.imm d)]) ++ dirty o.scalar s.base)

def width (k : Kind) : Width := if k = .single then .w4 else .w8

def getF (pub : Publish) (site : Nat) (source : Reg) (format : BitVec 32) : List Op :=
  pub site .getf [⟨.i64, .atomicOperand 24⟩]
    [⟨.ptr, .env⟩, ⟨.i32, .i32 (BitVec.ofNat 32 source.val)⟩, ⟨.i32, .i32 format⟩]

def binaryBits (source : Reg) : Op :=
  if source.val = 0 then .moveBitsImmediateI64 0
  else if source.val = 1 then .moveBitsImmediateI64 0x3ff0000000000000
  else .moveFrBitsI64 source

def storedBits (pub : Publish) (site : Nat) (k : Kind) (source : Reg) (o : Options) : List Op :=
  match k with
  | .single => getF pub site source 1
  | .significand => getF pub site source 2
  | .double =>
    if source.val ≤ 1 || o.sourceFormat == .binary then [binaryBits source]
    else if o.sourceFormat != .unknown then getF pub site source 0
    else
      let b := source.val / 64
      [.orFrNatSig b, .orFrExtension b, .orFrOrigin b] ++
      (if source.val % 64 = 0 then [] else [.shiftTags (source.val % 64)]) ++
      [if o.scalar.extractLowBit then .extractTagBit else .maskTagBit 1,
        .brcondNonzeroI64 .formatBit .formatSlow, binaryBits source,
        .branch .formatDone, .label .formatSlow] ++ getF pub site source 0 ++ [.label .formatDone]
  | _ => []

def transfer (pub : Publish) (site : Nat) (k : Kind) (s : Store) (o : Options)
    (probe : List ProbeOp) (mem : List AccessOp) : List Op :=
  match k with
  | .extended => pub site .extended [] (callArgs s)
  | .spill => pub site .spill [] (callArgs s)
  | _ => storedBits pub site k s.source o ++
    ((probe.map NativeOp.probe ++ mem.map NativeOp.access).map (.memory (grRef s.base)))

def cBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (s : Store) (o : Options) : List Op :=
  let rotate := cPublish host abi site .rotate [] [⟨.ptr, .env⟩]
  let disabled := cEmitHelper host abi (site + 1) (.raiseException 31 p.address 0 (slotArgument p))
  let consume := cEmitHelper host abi (site + 3) (.raiseNaT (1#64 <<< 33#64) (ipWithSlot p))
  let n := o.scalar.native
  let data := transfer (cPublish host abi) (site + 7) k s o
    (cProbe host abi (site + 8) n.virtualAddress n.merced (width k) n.caps)
    (cAlatWrappedStore host abi (site + 9) n.fullAlat (width k) o.scalar.plumbing)
  let fault := fun kind loc value => cMemoryFault host abi loc kind (grSource s.base)
    value (1#64 <<< 33#64) (ipWithSlot p)
  admission rotate disabled p s.source o.enabledBanks o.rotationSynced 0x200000000 ++
    (cStoreNat host abi (site + 2) p s.base (o.scalar.knownNaT s.base) true).map .store ++
    (if k = .spill then [] else fpNat p s.source o consume) ++
    alignmentOps (fault .debug) (fault .alignment (site + 6) (alignmentDescriptor k)) p k (grRef s.base) o (site + 4) ++
    data ++ writeback s o

def bodyIR (abi : Abi) (site : Nat) (p : Position) (k : Kind) (s : Store) (o : Options) : List Op :=
  let rotate := publish abi site .rotate [] [⟨.ptr, .env⟩]
  let disabled := emitHelper abi (site + 1) (.raiseException 31 p.address 0 (slotArgument p))
  let consume := emitHelper abi (site + 3) (.raiseNaT 0x200000000 (ipWithSlot p))
  let n := o.scalar.native
  let data := transfer (publish abi) (site + 7) k s o
    (expectedProbe abi (site + 8) n.virtualAddress n.merced (width k) n.caps)
    (alatWrappedStore abi (site + 9) n.fullAlat (width k) o.scalar.plumbing)
  let fault := fun kind loc value => expectedMemoryFault abi loc kind (grSource s.base)
    value 0x200000000 (ipWithSlot p)
  admission rotate disabled p s.source o.enabledBanks o.rotationSynced 0x200000000 ++
    (storeNat abi (site + 2) p s.base (o.scalar.knownNaT s.base) true).map .store ++
    (if k = .spill then [] else fpNat p s.source o consume) ++
    alignmentOps (fault .debug) (fault .alignment (site + 6) (referenceAlignment k)) p k (grRef s.base) o (site + 4) ++
    data ++ writeback s o

theorem bodyMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (k : Kind) (s : Store) (o : Options) : cBody host abi site p k s o = bodyIR abi site p k s o := by
  have debugCalls : (fun loc value => cMemoryFault host abi loc .debug (grSource s.base)
      value (1#64 <<< 33#64) (ipWithSlot p)) = (fun loc value =>
        expectedMemoryFault abi loc .debug (grSource s.base) value 0x200000000 (ipWithSlot p)) := by
    funext loc value
    exact memoryFaultTyped _ _ _ _ _ _ _ _
  simp only [cBody, bodyIR, callsMatch, helperPublication, storeNatMatches, alignmentDescriptorMatches,
    memoryFaultTyped, debugCalls, probePublication, alatStorePublication]
  rfl

-- Generic selected-slot dispatch with an independently checked placement
-- fault. A static true qualifier terminates the slot at that fault, while
-- a dynamic false qualifier continues around it.
def qualifyPlacement {Out : Type} (wrap : LoadOp → Out) (qp : Pred) (known : Option Bool)
    (rejected : Bool) (fault body : List Out) : Bool × List Out :=
  if known = some false then (true, [])
  else
    let selected := if rejected then fault else body
    if hasDynamicPredicate qp known then
      (true, wrap (.brcondEq (.predicate qp) (.imm 0) .predicate) ::
        selected ++ [wrap (.label .predicate)])
    else (!rejected, selected)

end TcgMemory.FpStorePublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation
open FpStorePublication (Kind)

def fpStoreForm : Kind → Form
  | .extended => .fpStore 48
  | .spill => .fpStore 59
  | .single => .fpStore 50
  | .double => .fpStore 51
  | .significand => .fpStore 49

def fpStoreSlot : Kind → UnitCode → Slot → Word → BitVec 8 → Observation
  | .extended => cSTFE
  | .spill => cSTF_SPILL
  | .single => cSTFS
  | .double => cSTFD
  | .significand => cSTF8

def fpStoreWire : Kind → Word → Word → Word → BitVec 2 → Observation
  | .extended => bundleSTFE
  | .spill => bundleSTF_SPILL
  | .single => bundleSTFS
  | .double => bundleSTFD
  | .significand => bundleSTF8

def legalFpStore (k : Kind) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (fpStoreForm k)
    s.low s.high s.index

private theorem legalFpStoreSlot (k : Kind) (r : Slot) (ip : Word) (index : BitVec 8)
    (legal : aEncoding (fpStoreForm k) r) :
    fpStoreSlot k mUnit r ip index = aRecord (fpStoreForm k) mUnit r ip index := by
  cases k <;> simp only [fpStoreSlot, fpStoreForm] at legal ⊢
  · dsimp only [aEncoding] at legal
    dsimp only [cSTFE, pSTFE, oSTFE, aRecord, aRecordTail, aQualifier, aR1, aR2, aR3,
      aPred, aBranchRegister, aStatusField, aFpPrecision, aImm, aPredUpdate,
      updateByRegister, updateByImmediate, memAcquire, memRelease, aUnc, aClearP2,
      aCheckFp, fpLoadAttributes, reg, imm9, mUnit]
    bv_decide
  · dsimp only [aEncoding] at legal
    dsimp only [cSTF_SPILL, pSTF_SPILL, oSTF_SPILL, aRecord, aRecordTail, aQualifier, aR1, aR2, aR3,
      aPred, aBranchRegister, aStatusField, aFpPrecision, aImm, aPredUpdate,
      updateByRegister, updateByImmediate, memAcquire, memRelease, aUnc, aClearP2,
      aCheckFp, fpLoadAttributes, reg, imm9, mUnit]
    bv_decide
  · dsimp only [aEncoding] at legal
    dsimp only [cSTFS, pSTFS, oSTFS, aRecord, aRecordTail, aQualifier, aR1, aR2, aR3,
      aPred, aBranchRegister, aStatusField, aFpPrecision, aImm, aPredUpdate,
      updateByRegister, updateByImmediate, memAcquire, memRelease, aUnc, aClearP2,
      aCheckFp, fpLoadAttributes, reg, imm9, mUnit]
    bv_decide
  · dsimp only [aEncoding] at legal
    dsimp only [cSTFD, pSTFD, oSTFD, aRecord, aRecordTail, aQualifier, aR1, aR2, aR3,
      aPred, aBranchRegister, aStatusField, aFpPrecision, aImm, aPredUpdate,
      updateByRegister, updateByImmediate, memAcquire, memRelease, aUnc, aClearP2,
      aCheckFp, fpLoadAttributes, reg, imm9, mUnit]
    bv_decide
  · dsimp only [aEncoding] at legal
    dsimp only [cSTF8, pSTF8, oSTF8, aRecord, aRecordTail, aQualifier, aR1, aR2, aR3,
      aPred, aBranchRegister, aStatusField, aFpPrecision, aImm, aPredUpdate,
      updateByRegister, updateByImmediate, memAcquire, memRelease, aUnc, aClearP2,
      aCheckFp, fpLoadAttributes, reg, imm9, mUnit]
    bv_decide

private theorem fpStorePhysical (k : Kind) (s : SlotInput) (legal : legalFpStore k s) :
    fpStoreWire k s.low s.high s.address s.index =
      aRecord (fpStoreForm k) mUnit (raw s) s.address (s.index.zeroExtend 8) := by
  obtain ⟨vt, ix, form, bits⟩ := legal
  have u : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := by cases k <;> exact form
  have notMlx (i : s.index = 1 ∨ s.index = 2) : ¬(templateBits s.low = 4 ∨ templateBits s.low = 5) := by
    intro mlx
    exact noOrdinaryInPair _ _ _ _ mlx i form
  have c (n : BitVec 2) : (FullDecodeImplementation.cSlot s.low s.high n).setWidth 41 =
      slotBits s.low s.high n := by rw [bundleSlot_matches]; simp
  have t : (cTemplate s.low).setWidth 5 = templateBits s.low := by rw [bundleTemplate_matches]; simp
  have pair1 : ¬((templateBits s.low = 4 ∨ templateBits s.low = 5) ∧ s.index = 1) :=
    fun p => notMlx (Or.inl p.2) p.1
  have pair2 : ¬((templateBits s.low = 4 ∨ templateBits s.low = 5) ∧ s.index = 2) :=
    fun p => notMlx (Or.inr p.2) p.1
  have pair2Extra (val : Bool) :
      ¬((templateBits s.low = 4 ∨ templateBits s.low = 5) ∧ s.index = 2 ∧ val = true) :=
    fun p => pair2 ⟨p.1, p.2.1⟩
  have single := legalFpStoreSlot k (raw s) s.address (s.index.zeroExtend 8) bits
  cases k <;> simp only [fpStoreWire, bundleSTFE, bundleSTF_SPILL, bundleSTFS, bundleSTFD, bundleSTF8, cBundle,
    t, c, definedTemplate_matches, vt, ix, true_and, and_self, if_true, if_false,
    pair1, pair2Extra, slotUnit_matches, u] <;> exact single

def expectedFpStore (r : Slot) : Store :=
  ⟨predValue (r.extractLsb' 0 6), regValue (r.extractLsb' 13 7), regValue (r.extractLsb' 20 7),
    .w8, false, if r.extractLsb' 37 4 == 7 then some (sdIncrement .st8 r) else none⟩

private theorem fpStoreFlags (x6 : BitVec 6) (r : Slot) :
    let tail := aRecordTail (.fpStore x6) r
    tail.getLsbD 16 = false ∧ tail.getLsbD 15 = (r.extractLsb' 37 4 == 7) := by
  simp only [aRecordTail, updateByRegister, updateByImmediate, BitVec.getLsbD_append]
  generalize aImm (.fpStore x6) r = addend
  bv_decide

private theorem fpStoreImm (x6 : BitVec 6) (r : Slot) :
    (aRecordTail (.fpStore x6) r).extractLsb' 82 64 = aImm (.fpStore x6) r := by
  dsimp only [aRecordTail]
  generalize aImm (.fpStore x6) r = w
  bv_decide

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
private theorem fpStoreFields (x6 : BitVec 6) (r : Slot) (ip : Word) (index : BitVec 8) :
    recordSpill (aRecord (.fpStore x6) mUnit r ip index) = expectedFpStore r := by
  have ⟨reg, imm⟩ := fpStoreFlags x6 r
  have qp : (aQualifier (.fpStore x6) r).extractLsb' 0 6 = r.extractLsb' 0 6 := qpField _
  have src : (aR2 (.fpStore x6) r).extractLsb' 0 7 = r.extractLsb' 13 7 := grField _
  have base : (aR3 (.fpStore x6) r).extractLsb' 0 7 = r.extractLsb' 20 7 := grField _
  unfold recordSpill expectedFpStore recordUpdate
  rw [recordProjection, qp, src, base, recordLowBit _ _ _ _ 16 (by decide),
    recordLowBit _ _ _ _ 15 (by decide), reg, imm]
  simp only [Bool.false_eq_true, if_false]
  by_cases inc : (r.extractLsb' 37 4 == 7) = true
  · have major := beq_iff_eq.mp inc
    rw [if_pos inc, if_pos inc, recordImmediate, fpStoreImm]
    simp only [aImm, major, if_true, storeUpdate, sdIncrement, isStore, imm9]
  · rw [if_neg inc, if_neg inc]
    rfl

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem fpStoreSelected (k : Kind) (s : SlotInput) (legal : legalFpStore k s) :
    let wire := fpStoreWire k s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ recordSpill wire = expectedFpStore (raw s) := by
  dsimp
  rw [fpStorePhysical _ _ legal]
  have bit : (aRecord (fpStoreForm k) mUnit (raw s) s.address (s.index.zeroExtend 8)).getLsbD 394 =
      true := aRecord_present _ _ _ _ _
  refine ⟨bit, ?_⟩
  cases k <;> exact fpStoreFields _ _ _ _

end TcgMemory.Encoded

namespace TcgMemory.FpStorePublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

def qualify (s : Store) (known : Option Bool) (frame body : List Op) : List Op :=
  if known = some false then []
  else if hasDynamicPredicate s.qp known then
    locals [.brcondEq (.predicate s.qp) (.imm 0) .predicate] ++ frame ++ body ++ locals [.label .predicate]
  else frame ++ body

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind) (s : Store)
    (o : Options) (cache : FrameCache) : List Op :=
  let known := o.scalar.knownPredicate
  let base := if s.update.isSome then
    (cFrame host abi site p s.base .frameBase (known == some true) cache).1 else []
  qualify s known (locals base) (cBody host abi (site + 1) p k s o)

def issueIR (abi : Abi) (site : Nat) (p : Position) (k : Kind) (s : Store)
    (o : Options) (cache : FrameCache) : List Op :=
  let known := o.scalar.knownPredicate
  let base := if s.update.isSome then
    (frame abi site p s.base .frameBase (known == some true) cache).1 else []
  qualify s known (locals base) (bodyIR abi (site + 1) p k s o)

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind) (s : Store)
    (o : Options) (cache : FrameCache) :
    cIssue host abi site p k s o cache = issueIR abi site p k s o cache := by
  simp only [cIssue, issueIR, frameMatches, bodyMatches]

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | body (op : Op)
  deriving DecidableEq

def options (s : Encoded.SlotInput) (c : IA64Add.Context) (z o : Word) (opts : Options) : Options :=
  {opts with scalar := AlatLoadPublication.options s c z o opts.scalar}

def cFpStoreSlot (host : Host) (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : Option (List SlotOp) :=
  let wire := Encoded.fpStoreWire k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let params := Encoded.recordSpill wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) k params (options s c z o opts) cache
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.map .body ++
      (IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext).map .control)
  else none

def fpStoreSlotIR (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : List SlotOp :=
  let params := Encoded.expectedFpStore (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) k params (options s c z o opts) cache
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.map .body ++
    (IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext).map .control

theorem wholeFpStore (k : Kind) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word)
    (legal : Encoded.legalFpStore k s) :
    cFpStoreSlot host abi site k s state ctx ri z o opts cache tb pcNext =
      some (fpStoreSlotIR abi site k s state ctx ri z o opts cache tb pcNext) := by
  obtain ⟨selected, params⟩ := Encoded.fpStoreSelected k s legal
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
  simp only [cFpStoreSlot, fpStoreSlotIR, selected, if_true, params, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev stfePublication := wholeFpStore .extended
abbrev stfSpillPublication := wholeFpStore .spill
abbrev stfsPublication := wholeFpStore .single
abbrev stfdPublication := wholeFpStore .double
abbrev stf8Publication := wholeFpStore .significand

end TcgMemory.FpStorePublication
