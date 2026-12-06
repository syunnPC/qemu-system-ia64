/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.SpecLoadPublication

open ScalarPublication
open IA64GenericTail (Abi Operand Operation Ref)
open IA64HelperEmitters (Host Metadata)

inductive Call where
  | combined | probe | probePa | setPa
  deriving DecidableEq

inductive Label where
  | loaded | done | failed
  deriving DecidableEq

inductive Op where
  | localOp (op : LoadOp)
  | call (op : Operation)
  | alat (op : AlatLoadPublication.Op)
  | mov (dest source : Ref)
  | brcond (nonzero : Bool) (source : Ref) (literal : Word) (target : Label)
  | natBranch (source : Reg64)
  | branch (target : Label)
  | label (target : Label)
  | loadTemp (op : NativeOp)
  deriving DecidableEq

def locals (ops : List LoadOp) : List Op := ops.map .localOp

def outLow : Ref := .atomicOperand 16
def outHigh : Ref := .atomicOperand 17
def value : Ref := .atomicOperand 18
def pa : Ref := .atomicOperand 19
def ok : Ref := .atomicOperand 20

def i64 (r : Ref) : Operand := ⟨.i64, r⟩

def i32 (v : BitVec 32) : Operand := ⟨.i32, .i32 v⟩

def halves (hostBig : Bool) : List Operand :=
  if hostBig then [i64 outHigh, i64 outLow] else [i64 outLow, i64 outHigh]

def meta (host : Host) : Call → Metadata
  | .combined => (IA64HelperEmitters.compiled_speculative_int_load host).metadata
  | .probe => (IA64HelperEmitters.compiled_speculative_int_probe host).metadata
  | .probePa => (IA64HelperEmitters.compiled_speculative_int_probe_pa host).metadata
  | .setPa => (IA64HelperEmitters.compiled_set_alat_pa host).metadata

def declaration : Call → IA64HelperEmitters.Declaration
  | .combined => ⟨"speculative_int_load", .i128, [.env, .i64, .i32, .i32], 2⟩
  | .probe => ⟨"speculative_int_probe", .i64, [.env, .i64, .i32], 2⟩
  | .probePa => ⟨"speculative_int_probe_pa", .i128, [.env, .i64, .i32], 2⟩
  | .setPa => ⟨"set_alat_pa", .noResult, [.env, .i32, .i64, .i32, .i64, .i64], 2⟩

theorem metadataMatches (host : Host) (k : Call) :
    meta host k = IA64HelperEmitters.expectedMetadata (declaration k) := by
  cases host <;> cases k <;> decide

abbrev Publish := Nat → Call → List Operand → List Operand → List Op

def sourceCall (host : Host) (abi : Abi) : Publish := fun site k outputs inputs =>
  (IA64GenericTail.cAppendCall abi site outputs inputs (meta host k)).map .call

def publish (abi : Abi) : Publish := fun site k outputs inputs =>
  (IA64GenericTail.appendCall abi site outputs inputs
    (IA64HelperEmitters.expectedMetadata (declaration k))).map .call

theorem callsMatch (host : Host) (abi : Abi) : sourceCall host abi = publish abi := by
  funext site k outputs inputs
  simp only [sourceCall, publish, metadataMatches, IA64GenericTail.callPublication]

structure Context where
  scalar : LoadOptions
  pluginEnabled : Bool

def uncanonicalMemOp (w : Width) (opts : Options) : BitVec 32 :=
  (ScalarPublication.sizeCode w).zeroExtend 32 ||| (if requestedEndian w opts then 0x10 else 0)

def helperDescriptor (w : Width) (opts : Options) : BitVec 32 :=
  memopIdx (uncanonicalMemOp w opts) opts.mmu

def referenceDescriptor (w : Width) (opts : Options) : BitVec 32 :=
  let code : BitVec 32 := match w with | .w1 => 0 | .w2 => 1 | .w4 => 2 | .w8 => 3
  let swap : BitVec 32 := if w.bytes != 1 && opts.guestBig != opts.hostBig then 0x200 else 0
  (code <<< 5) ||| swap ||| opts.mmu.zeroExtend 32

theorem descriptorMatches (w : Width) (opts : Options) :
    helperDescriptor w opts = referenceDescriptor w opts := by
  cases gb : opts.guestBig <;> cases hb : opts.hostBig <;> cases w <;>
    simp [helperDescriptor, referenceDescriptor, uncanonicalMemOp, Width.bytes,
      ScalarPublication.sizeCode, requestedEndian, memopIdx, gb, hb] <;> bv_decide

def srcSnapshots (l : Load) (o : LoadOptions) : List LoadOp :=
  (match l.update with
   | .register inc =>
       (readNat o l.base .baseNaT).1 ++ (readNat o inc .incrementNaT).1 ++
         [.mov .increment (grRef inc)]
   | _ => []) ++ [.mov .address (grRef l.base)]

def zeroDest (l : Load) (o : LoadOptions) : List LoadOp :=
  if l.base = 0 then [] else
    match l.update with
    | .immediate delta =>
      (if delta = 0 then [] else [.add (.gr l.base) (.gr l.base) (.imm delta)]) ++ dirty o l.base
    | _ => []

def failedResult (l : Load) (o : LoadOptions) : List LoadOp :=
  [.mov (.gr l.target) (.imm 0)] ++ dirty o l.target ++
    (if o.knownNaT l.target = .set then [] else
      [.or (natRef l.target) (natRef l.target) (.imm (oneBit l.target))])

def natGuard (l : Load) (o : LoadOptions) : List Op :=
  if o.knownNaT l.base = .unknown then
    let (read, bit) := readNat o l.base .clearedBaseNaT
    locals read ++ [.natBranch bit]
  else []

def loads (pub : Publish) (alat : Nat → AlatLoadPublication.Call → List Op)
    (device : Bool) (record : Bool) (descriptor : BitVec 32) (l : Load) (o : LoadOptions)
    (slow : List Op) (ordinary : List LoadOp) : List Op :=
  let addr := AlatLoadPublication.addr
  let env := AlatLoadPublication.env
  let size := i32 (BitVec.ofNat 32 l.width.bytes)
  let split := halves o.plumbing.hostBig
  let begin := if record then alat 0 .begin else []
  if device then
    begin ++ pub 1 .combined split [env, addr, i32 descriptor, i32 (if record then 1 else 0)] ++
      [.mov value outLow, .mov pa outHigh, .brcond false pa 0xfffffffffffffffe .failed,
       .brcond true pa 0xfffffffffffffffd .loaded, .mov pa value] ++
      slow ++ [.label .loaded, .mov (.gr l.target) value]
  else
    begin ++
      (if record then
        pub 1 .probePa split [env, addr, size] ++ [.mov ok outLow, .mov pa outHigh]
       else pub 1 .probe [i64 ok] [env, addr, size]) ++
      [.brcond false ok 0 .failed] ++ locals ordinary

def body (pub : Publish) (alat : Nat → AlatLoadPublication.Call → List Op)
    (advanced : Bool) (descriptor : BitVec 32) (l : Load) (o : Context) (p : Position)
    (probe : List ProbeOp) (load : List ScalarPublication.Op) : List Op :=
  let opts := o.scalar
  if l.target = 0 then locals (zeroDest l opts)
  else
    let record := advanced && opts.native.fullAlat
    let enabled := opts.plumbing.mmu != 0 && !o.pluginEnabled && !opts.native.merced
    let slow := (probe.map NativeOp.probe ++ load.map (fun op => NativeOp.access (.scalar op))).map .loadTemp
    let ordinary := decodeProbe l.target probe ++ memOps l.target load
    let pass := natGuard l opts ++ locals (syncIP p) ++ loads pub alat enabled record descriptor l opts slow ordinary ++
      locals (clearNat opts l.target (opts.knownNaT l.target)) ++
      (if record then pub 2 .setPa [] [AlatLoadPublication.env, i32 (BitVec.ofNat 32 l.target.val),
          AlatLoadPublication.addr, i32 (BitVec.ofNat 32 l.width.bytes), AlatLoadPublication.result .begin, i64 pa]
        else []) ++
      [.branch .done, .label .failed]
    let fail := (if record then alat 3 .remove else []) ++ locals (failedResult l opts)
    let attempt := opts.knownNaT l.base != .set
    locals (srcSnapshots l opts) ++ (if attempt then pass else []) ++ fail ++
      (if attempt then [.label .done] else []) ++ locals (writeback opts l (opts.knownNaT l.base))

def cEntered (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (advanced : Bool) (l : Load) (o : Context) : List Op :=
  let opts := o.scalar
  let alat := fun step k =>
    (AlatLoadPublication.cCall host abi (site + 4 + step) l .advanced k).map Op.alat
  body (fun step => sourceCall host abi (site + step)) alat advanced
    (helperDescriptor l.width opts.plumbing) l o p
    (cProbe host abi (site + 8) opts.native.virtualAddress opts.native.merced l.width opts.native.caps)
    (qemuLd l.width opts.plumbing)

def entered (abi : Abi) (site : Nat) (p : Position)
    (advanced : Bool) (l : Load) (o : Context) : List Op :=
  let opts := o.scalar
  let alat := fun step k =>
    (AlatLoadPublication.callIR abi (site + 4 + step) l .advanced k).map Op.alat
  body (fun step => publish abi (site + step)) alat advanced
    (referenceDescriptor l.width opts.plumbing) l o p
    (expectedProbe abi (site + 8) opts.native.virtualAddress opts.native.merced l.width opts.native.caps)
    (scalarPlan true l.width opts.plumbing)

theorem enteredMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (advanced : Bool) (l : Load) (o : Context) :
    cEntered host abi site p advanced l o = entered abi site p advanced l o := by
  have alat : (fun step k => (AlatLoadPublication.cCall host abi (site + 4 + step) l .advanced k).map Op.alat) =
      (fun step k => (AlatLoadPublication.callIR abi (site + 4 + step) l .advanced k).map Op.alat) := by
    funext step k
    rw [AlatLoadPublication.callMatches]
  simp only [cEntered, entered, callsMatch, descriptorMatches, probePublication,
    (genericPublication l.width o.scalar.plumbing).1, alat]

end TcgMemory.SpecLoadPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation

inductive SpecOpcode where
  | ld1s | ld2s | ld4s | ld8s | ld1sa | ld2sa | ld4sa | ld8sa

def SpecOpcode.advanced : SpecOpcode → Bool
  | .ld1sa | .ld2sa | .ld4sa | .ld8sa => true
  | _ => false

def SpecOpcode.width : SpecOpcode → Width
  | .ld1s | .ld1sa => .w1
  | .ld2s | .ld2sa => .w2
  | .ld4s | .ld4sa => .w4
  | .ld8s | .ld8sa => .w8

def SpecOpcode.mode (k : SpecOpcode) : BitVec 6 :=
  (if k.advanced then 12 else 4) + sizeCode k.width

def specLoadWire : SpecOpcode → Word → Word → Word → BitVec 2 → Observation
  | .ld1s => bundleLD1S
  | .ld2s => bundleLD2S
  | .ld4s => bundleLD4S
  | .ld8s => bundleLD8S
  | .ld1sa => bundleLD1SA
  | .ld2sa => bundleLD2SA
  | .ld4sa => bundleLD4SA
  | .ld8sa => bundleLD8SA

theorem specLoadDecoder (k : SpecOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.load k.mode none none) (specLoadWire k) := by
  cases k
  case ld1s => exact LD1S_complete
  case ld2s => exact LD2S_complete
  case ld4s => exact LD4S_complete
  case ld8s => exact LD8S_complete
  case ld1sa => exact LD1SA_complete
  case ld2sa => exact LD2SA_complete
  case ld4sa => exact LD4SA_complete
  case ld8sa => exact LD8SA_complete

def legalSpecLoad (k : SpecOpcode) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.load k.mode none none)
    s.low s.high s.index

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem specLoadSelected (k : SpecOpcode) (s : SlotInput) (legal : legalSpecLoad k s) :
    let wire := specLoadWire k s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ recordLoadVariant k.width wire = expectedLoadVariant k.width none (raw s) := by
  dsimp
  have bound := specLoadDecoder k s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  exact loadVariantRecord _ _ _ _ _ _

end TcgMemory.Encoded

namespace TcgMemory.SpecLoadPublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)


def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (advanced : Bool)
    (l : Load) (o : Context) (cache : FrameCache) : Bool × List Op :=
  let known := o.scalar.knownPredicate
  let commit := known == some true
  let (dest, cache) := cFrame host abi site p l.target .frameDest commit cache
  let base := if updated l.update then (cFrame host abi (site + 1) p l.base .frameBase commit cache).1 else []
  AlatLoadPublication.qualifyLoad Op.localOp l known dest base (locals (cIllegal host abi (site + 2) p))
    (cEntered host abi (site + 3) p advanced l o)

def issueIR (abi : Abi) (site : Nat) (p : Position) (advanced : Bool)
    (l : Load) (o : Context) (cache : FrameCache) : Bool × List Op :=
  let known := o.scalar.knownPredicate
  let commit := known == some true
  let (dest, cache) := frame abi site p l.target .frameDest commit cache
  let base := if updated l.update then (frame abi (site + 1) p l.base .frameBase commit cache).1 else []
  AlatLoadPublication.qualifyLoad Op.localOp l known dest base (locals (illegal abi (site + 2) p))
    (entered abi (site + 3) p advanced l o)

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (advanced : Bool)
    (l : Load) (o : Context) (cache : FrameCache) :
    cIssue host abi site p advanced l o cache = issueIR abi site p advanced l o cache := by
  simp only [cIssue, issueIR, frameMatches, illegalMatches, enteredMatches]

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | operation (op : Op)
  deriving DecidableEq

def options (s : Encoded.SlotInput) (c : IA64Add.Context) (z o : Word) (opts : Context) : Context :=
  {opts with scalar := AlatLoadPublication.options s c z o opts.scalar}

def cSpecSlot (host : Host) (abi : Abi) (site : Nat) (k : Encoded.SpecOpcode) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Context) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : Option (List SlotOp) :=
  let wire := Encoded.specLoadWire k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let l := Encoded.recordLoadVariant k.width wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) k.advanced l (options s c z o opts) cache
    let post := if body.1 then IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext else []
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.2.map .operation ++
      post.map .control)
  else none

def specSlot (abi : Abi) (site : Nat) (k : Encoded.SpecOpcode) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Context) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : List SlotOp :=
  let l := Encoded.expectedLoadVariant k.width none (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) k.advanced l (options s c z o opts) cache
  let post := if body.1 then IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext else []
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.2.map .operation ++
    post.map .control

theorem wholeSpecLoad (k : Encoded.SpecOpcode) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : Context) (cache : FrameCache) (tb : TbContext) (pcNext : Word)
    (legal : Encoded.legalSpecLoad k s) (_abi64 : abi.pointer64 = true) :
    cSpecSlot host abi site k s state ctx ri z o opts cache tb pcNext =
      some (specSlot abi site k s state ctx ri z o opts cache tb pcNext) := by
  obtain ⟨selected, load⟩ := Encoded.specLoadSelected k s legal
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
  simp only [cSpecSlot, specSlot, selected, if_true, load, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev ld1sPublication := wholeSpecLoad .ld1s
abbrev ld2sPublication := wholeSpecLoad .ld2s
abbrev ld4sPublication := wholeSpecLoad .ld4s
abbrev ld8sPublication := wholeSpecLoad .ld8s
abbrev ld1saPublication := wholeSpecLoad .ld1sa
abbrev ld2saPublication := wholeSpecLoad .ld2sa
abbrev ld4saPublication := wholeSpecLoad .ld4sa
abbrev ld8saPublication := wholeSpecLoad .ld8sa

end TcgMemory.SpecLoadPublication
