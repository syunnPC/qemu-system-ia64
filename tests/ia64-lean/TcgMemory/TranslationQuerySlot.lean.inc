/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.TranslationQueryPublication

open ScalarPublication
open IA64HelperEmitters (Host Declaration Metadata)
open IA64GenericTail (Abi Operand Operation Ref)

inductive Kind where
  | physicalAddress | accessKey | hash | tag
  deriving DecidableEq

structure Operands where
  qp : Pred
  dest : Reg
  src : Reg

structure Model where
  cpl : Option (BitVec 2)
  virtualization : Bool
  vaMsb : BitVec 8
  extract : Nat → Bool

inductive VReg where
  | input (r : Reg) | literal (value : Word) | sign | expected | value (reg : Reg64)
  deriving DecidableEq

inductive Op where
  | ordinary (op : LoadOp)
  | helper (op : Operation)
  | andPsrI64 (mask : Word)
  | brcondPsrZeroI64 (label : Nat)
  | label (label : Nat)
  | stIsrI64 (value : Word)
  | moveResultI64 (dest : Reg) (source : Ref)
  | movVaI64 (dest : VReg) (value : Word)
  | moveVaRegI64 (dst src : VReg)
  | shrVaI64 (dst src : VReg) (amount : Nat)
  | extractVaI64 (reg : VReg) (length : Nat)
  | andVaI64 (reg : VReg) (mask : Word)
  | negVaI64 (dst src : VReg)
  | xorVaI64 (dst a b : VReg)
  | setcondNeVaI64 (dst : VReg) (test : Word)
  deriving DecidableEq

def plain (ops : List LoadOp) : List Op := ops.map .ordinary

def declaration : Kind → Declaration
  | .physicalAddress => ⟨"tpa", .i64, [.env, .i64], 0⟩
  | .accessKey => ⟨"tak", .i64, [.env, .i64], 0⟩
  | .hash => ⟨"thash", .i64, [.env, .i64], 5⟩
  | .tag => ⟨"ttag", .i64, [.env, .i64], 5⟩

def wrapper (host : Host) : Kind → IA64HelperEmitters.Wrapper
  | .physicalAddress => IA64HelperEmitters.compiled_tpa host
  | .accessKey => IA64HelperEmitters.compiled_tak host
  | .hash => IA64HelperEmitters.compiled_thash host
  | .tag => IA64HelperEmitters.compiled_ttag host

def args (site : Nat) (r : Reg) : List Operand :=
  [⟨.i64, .atomicOperand site⟩, ⟨.ptr, .env⟩, ⟨.i64, if r = 0 then .i64 0 else .gr r⟩]

def cCall (host : Host) (abi : Abi) (site : Nat) (kind : Kind) (r : Reg) : List Operation :=
  let w := wrapper host kind
  let op (p : IA64HelperEmitters.Operand) : Operand :=
    ⟨p.conversion, ((args site r)[p.parameter]?.getD ⟨.ptr, .env⟩).ref⟩
  IA64GenericTail.cAppendCall abi site (w.result.map op).toList (w.inputs.map op) w.metadata

def call (abi : Abi) (site : Nat) (kind : Kind) (r : Reg) : List Operation :=
  IA64GenericTail.appendCall abi site [⟨.i64, .atomicOperand site⟩] (args site r).tail
    (IA64HelperEmitters.expectedMetadata (declaration kind))

theorem callMatches (host : Host) (abi : Abi) (site : Nat) (k : Kind) (r : Reg) :
    cCall host abi site k r = call abi site k r := by
  cases host <;> cases k <;> simp only [cCall, IA64GenericTail.callPublication] <;> rfl

abbrev EmitHelper := Nat → IA64GenericTail.Helper → List Operation

def raiseFault (emit : EmitHelper) (site : Nat) (p : Position) (code : BitVec 32) : List Op :=
  plain [.mov .ip (.imm p.address)] ++
    (emit site (.raiseException code p.address p.raw (slotArgument p))).map .helper

def reportAccess : Kind → Option Word
  | .physicalAddress => some 0
  | .accessKey => some 3
  | _ => none

def privilege (emit : EmitHelper) (site : Nat) (p : Position) (k : Kind) (m : Model) : List Op :=
  match reportAccess k with
  | none => []
  | some access =>
    let fault := .stIsrI64 (0x800000010 ||| access) :: raiseFault emit site p 25
    match m.cpl with
    | some 0 => []
    | some _ => fault
    | none => [.andPsrI64 0x300000000, .brcondPsrZeroI64 site] ++ fault ++ [.label site]

def consume (emit : EmitHelper) (site : Nat) (p : Position) (k : Kind) (r : Reg)
    (known : KnownNaT) : List Op :=
  match reportAccess k with
  | none => []
  | some access =>
    let fault := plain [.mov .ip (.imm p.address)] ++
      (emit site (.raiseNaT (0x800000000 ||| access) (ipWithSlot p))).map .helper
    if r = 0 then [] else
      match known with
      | .clear => []
      | .set => fault
      | .unknown => plain [.brcondTstEq (natRef r) (.imm (oneBit r)) .nat] ++ fault ++ plain [.label .nat]

def virtualGuard (emit : EmitHelper) (site : Nat) (p : Position) (m : Model) : List Op :=
  if m.virtualization then [.andPsrI64 0x400000000000, .brcondPsrZeroI64 site] ++
    raiseFault emit site p 33 ++ [.label site]
  else []

def lowMask (m : Model) (r : VReg) (bits : Nat) : Op :=
  if m.extract bits then .extractVaI64 r bits
  else .andVaI64 r ((1#64 <<< BitVec.ofNat 64 bits) - 1)

def cLowMask (m : Model) (r : VReg) (bits : Nat) : Op :=
  let amount := BitVec.ofNat 64 bits
  let value := (1#64 <<< amount) - 1
  if (value &&& (value + 1)) == 0 && m.extract bits then .extractVaI64 r bits
  else .andVaI64 r value

theorem cLowMaskMatches (m : Model) (r : VReg) (bits : Nat)
    (bounds : 0 < bits ∧ bits < 64) : cLowMask m r bits = lowMask m r bits := by
  have simple (amount : BitVec 64) :
      (((1#64 <<< amount) - 1) &&& (1#64 <<< amount)) = 0 := by bv_decide
  have add (amount : BitVec 64) : (1#64 <<< amount) - 1 + 1 = 1#64 <<< amount := by bv_decide
  have _ := bounds
  simp only [cLowMask, lowMask, add, simple, beq_self_eq_true, Bool.true_and]

def vaCheck (mask : Model → VReg → Nat → Op) (m : Model) (r : Reg) (out : Reg64) : List Op :=
  let n := m.vaMsb.toNat
  let value := VReg.value out
  let src := if r = 0 then VReg.literal 0 else VReg.input r
  if n ≥ 60 then [.movVaI64 value 0] else
    [if n = 0 then
        if r = 0 then .movVaI64 .sign 0 else .moveVaRegI64 .sign (.input r)
      else .shrVaI64 .sign src n,
      mask m .sign 1, .negVaI64 .expected .sign, mask m .expected (60 - n),
      .shrVaI64 value src (n + 1), mask m value (60 - n),
      .xorVaI64 value value .expected, .setcondNeVaI64 value 0]

theorem vaMatches (m : Model) (r : Reg) (out : Reg64) :
    vaCheck cLowMask m r out = vaCheck lowMask m r out := by
  by_cases high : 60 ≤ m.vaMsb.toNat
  · simp only [vaCheck, high, if_true]
  · have count : 0 < 60 - m.vaMsb.toNat ∧ 60 - m.vaMsb.toNat < 64 := by omega
    simp only [vaCheck, high, if_false, cLowMaskMatches _ _ 1 (by decide),
      cLowMaskMatches _ _ _ count]

def setNat (o : LoadOptions) (r : Reg) : List LoadOp :=
  dirty o r ++ (if o.knownNaT r = .set then [] else
      [.or (natRef r) (natRef r) (.imm (oneBit r))])

def writeback (va : Model → Reg → Reg64 → List Op) (site : Nat) (o : LoadOptions) (i : Operands) (kind : Kind) (m : Model) : List Op :=
  if i.dest = 0 then [] else
    match reportAccess kind with
    | some _ => .moveResultI64 i.dest (.atomicOperand site) :: plain (clearNat o i.dest (o.knownNaT i.dest))
    | none =>
      let update := match o.knownNaT i.src with
        | .set => plain (setNat o i.dest)
        | .clear => va m i.src .newNaT ++ plain (assignNat o i.dest (o.knownNaT i.dest))
        | .unknown =>
          let read := readNat o i.src .newNaT
          va m i.src .baseNaT ++ plain (read.1 ++ [.or .newNaT read.2 .baseNaT] ++
            assignNat o i.dest (o.knownNaT i.dest))
      update ++ [.moveResultI64 i.dest (.atomicOperand site)]

def body (emit : EmitHelper) (publish : List Operation)
    (va : Model → Reg → Reg64 → List Op) (site : Nat) (p : Position) (k : Kind)
    (i : Operands) (o : LoadOptions) (m : Model) : List Op :=
  privilege emit (site + 1) p k m ++ consume emit (site + 2) p k i.src (o.knownNaT i.src) ++
    virtualGuard emit (site + 3) p m ++ (if k = .physicalAddress then plain (syncIP p) else []) ++
    publish.map .helper ++ writeback va (site + 4) o i k m

def guarded (i : Operands) (o : LoadOptions) (frame issue : List Op) : List Op :=
  if o.knownPredicate = some false then []
  else if hasDynamicPredicate i.qp o.knownPredicate then
    plain [.brcondEq (.predicate i.qp) (.imm 0) .predicate] ++ frame ++ issue ++ plain [.label .predicate]
  else frame ++ issue

def cEmit (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (i : Operands) (o : LoadOptions) (m : Model) (cache : FrameCache) : List Op :=
  let frames := plain (cFrame host abi site p i.dest .frameDest (o.knownPredicate == some true) cache).1
  guarded i o frames (body (IA64GenericTail.cEmitHelper host abi) (cCall host abi (site + 4) k i.src) (vaCheck cLowMask) site p k i o m)

def emit (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (i : Operands) (o : LoadOptions) (m : Model) (cache : FrameCache) : List Op :=
  let frames := plain (frame abi site p i.dest .frameDest (o.knownPredicate == some true) cache).1
  guarded i o frames (body (IA64GenericTail.emitHelper abi) (call abi (site + 4) k i.src) (vaCheck lowMask) site p k i o m)

theorem emitMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind)
    (i : Operands) (o : LoadOptions) (m : Model) (cache : FrameCache) :
    cEmit host abi site p k i o m cache = emit abi site p k i o m cache := by
  have helpers : IA64GenericTail.cEmitHelper host abi = IA64GenericTail.emitHelper abi :=
    funext fun n => funext (IA64GenericTail.helperPublication host abi n)
  simp only [cEmit, emit, frameMatches, callMatches, helpers, funext fun model => funext fun r => funext (vaMatches model r)]

end TcgMemory.TranslationQueryPublication

namespace TcgMemory.TranslationQueryPublication

open ScalarPublication
open FullDecodeSpec (Observation BundleContract aBundle aBundleEncoding templateBits)
open FullDecodeImplementation
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

def form : Kind → FullDecodeSpec.Form
  | .physicalAddress => .mSystem 1 30 .fromIndexed
  | .accessKey => .mSystem 1 31 .fromIndexed
  | .hash => .mSystem 1 26 .fromIndexed
  | .tag => .mSystem 1 27 .fromIndexed

def decode : Kind → Word → Word → Word → BitVec 2 → Observation
  | .physicalAddress => bundleTPA
  | .accessKey => bundleTAK
  | .hash => bundleTHASH
  | .tag => bundleTTAG

theorem decodeMatches (k : Kind) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (form k) (decode k) := by
  cases k
  · exact TPA_complete
  · exact TAK_complete
  · exact THASH_complete
  · exact TTAG_complete

def legal (k : Kind) (s : Encoded.SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (form k) s.low s.high s.index

def fields (wire : Observation) : Operands :=
  let qp := wire.extractLsb' 218 6
  let dest := wire.extractLsb' 210 7
  let src := wire.extractLsb' 194 7
  ⟨⟨qp.toNat, qp.isLt⟩, ⟨dest.toNat, dest.isLt⟩, ⟨src.toNat, src.isLt⟩⟩

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | body (op : Op)
  deriving DecidableEq

def cSlot (host : Host) (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (m : Model) (cache : FrameCache) (tb : TbContext)
    (pcNext : Word) : Option (List SlotOp) :=
  let wire := decode k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let ir := cEmit host abi (site + 5) (positionOf s) k (fields wire) (loadControls s c z o opts) m cache
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ ir.map .body ++
      (IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext).map .control)
  else none

def slotIR (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput) (state : IA64Slot.State)
    (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word) (opts : LoadOptions)
    (m : Model) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : List SlotOp :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (form k) s.low s.high s.address s.index
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let ir := emit abi (site + 5) (positionOf s) k (fields wire) (loadControls s c z o opts) m cache
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ ir.map .body ++
    (IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext).map .control

def Contract (k : Kind) : Prop :=
  ∀ (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput) (state : IA64Slot.State)
    (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word) (opts : LoadOptions)
    (m : Model) (cache : FrameCache) (tb : TbContext) (pcNext : Word), legal k s →
    cSlot host abi site k s state ctx ri z o opts m cache tb pcNext =
      some (slotIR abi site k s state ctx ri z o opts m cache tb pcNext)

theorem publication (k : Kind) : Contract k := by
  intro host abi site s state ctx ri z o opts m cache tb pcNext assigned
  obtain ⟨decoded, selected⟩ := decodeMatches k s.low s.high s.address s.index
  have stop := IA64Add.emittedStop_matches (templateBits s.low) s.index assigned.1
  have context : lookupContext s ctx ri true = lookupContext s ctx ri false := by
    simp [lookupContext, stop]
  have rt : ∀ value, (lookupContext s ctx ri false).knownRI = some value → value < 256#64 := by
    cases ri with
    | none => simp [lookupContext]
    | some x =>
      intro value eq
      have hx := Option.some.inj eq
      rw [← hx]
      bv_decide
  unfold cSlot
  rw [if_pos (selected.mpr assigned)]
  simp only [slotIR, decoded, context, emitMatches, IA64SystemM24.publicationFor,
    IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

theorem physicalAddressPublication : Contract .physicalAddress := publication _
theorem accessKeyPublication : Contract .accessKey := publication _
theorem hashPublication : Contract .hash := publication _
theorem tagPublication : Contract .tag := publication _

end TcgMemory.TranslationQueryPublication
