/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.FpLoadPublication

open ScalarPublication
open IA64HelperEmitters (Host Metadata)
open IA64GenericTail (Abi Operand Ref Operation)

structure Flags where
  speculative : Bool
  advanced : Bool
  check : Bool
  clear : Bool

inductive Helper where
  | load | unpackSingle | lookup | begin | allowed | allocate | invalidate | probe | probePa | setPa
  deriving DecidableEq

inductive Label where
  | miss | failed | done | recordDone | singleZero | singleSlow | singleDone
  deriving DecidableEq

inductive Alu where
  | band | bor | shl | shr | add
  deriving DecidableEq

inductive FrField where
  | nat | sig | intOrigin | extValid
  deriving DecidableEq

inductive Op where
  | fp (op : FpStorePublication.Op)
  | scalar (op : LoadOp)
  | call (op : Operation)
  | brcond (ne : Bool) (value : Ref) (literal : Word) (target : Label)
  | baseNaTBranch (source : Reg64)
  | branch (target : Label)
  | label (target : Label)
  | mov (dest source : Ref)
  | arithmeticI64 (op : Alu) (dest left right : Ref)
  | extractI64 (dest source : Ref) (start width : Nat)
  | brcondGtu (value : Ref) (literal : Word) (target : Label)
  | memory (dest : Option Reg) (op : NativeOp)
  | writeFr (dest : Reg) (source : Ref)
  | wideMemory (op : WideNative.Op)
  | ldParity8uI32
  | extractParityI32 (offset width : Nat)
  | andParityI32 (mask : BitVec 32)
  | brcondParityI32 (nonzero : Bool) (literal : BitVec 32)
  | labelParity
  | stFrIntValueI64 (reg : Reg)
  | movLiteralFrI64 (reg : Reg) (value : Word)
  | movLiteralFrTagI64 (field : FrField) (bank : Nat) (value : Word)
  | andFrTagI64 (field : FrField) (bank : Nat) (mask : Word)
  | extractFrTagI64 (field : FrField) (bank : Nat) (offset width : Nat)
  | orFrTagI64 (field : FrField) (bank : Nat) (mask : Word)
  | movLiteralPsrI64 (value : Word)
  | orPsrI64 (mask : Word)
  | stRotatingLive8I32 (value : BitVec 32)
  deriving DecidableEq

structure Options where
  fill : FpLoadFillPublication.Options
  writtenBanks : BitVec 2
  rotatingLive : Bool
  extractSign : Bool
  extractLow31 : Bool
  extractLow32 : Bool
  andOneImmediate : Bool

def localOps (ops : List LoadOp) : List Op := ops.map .scalar

def metadata (host : Host) : Helper → Metadata
  | .load => (IA64HelperEmitters.compiled_ldfe host).metadata
  | .unpackSingle => (IA64HelperEmitters.compiled_setf_s host).metadata
  | .lookup => (IA64HelperEmitters.compiled_check_load_alat_fp_addr host).metadata
  | .begin => (IA64HelperEmitters.compiled_alat_load_begin host).metadata
  | .allowed => (IA64HelperEmitters.compiled_advanced_load_allowed host).metadata
  | .allocate => (IA64HelperEmitters.compiled_set_alat_fp host).metadata
  | .invalidate => (IA64HelperEmitters.compiled_invalidate_alat_fp_reg host).metadata
  | .probe => (IA64HelperEmitters.compiled_speculative_probe host).metadata
  | .probePa => (IA64HelperEmitters.compiled_speculative_probe_pa host).metadata
  | .setPa => (IA64HelperEmitters.compiled_set_alat_pa host).metadata

def declaration : Helper → IA64HelperEmitters.Declaration
  | .load => ⟨"ldfe", .noResult, [.env, .i32, .i64], 0⟩
  | .unpackSingle => ⟨"setf_s", .noResult, [.env, .i32, .i64], 0⟩
  | .lookup => ⟨"check_load_alat_fp_addr", .i64, [.env, .i32, .i64, .i32, .i32], 2⟩
  | .begin => ⟨"alat_load_begin", .i64, [.env], 1⟩
  | .allowed => ⟨"advanced_load_allowed", .i64, [.env, .i64], 2⟩
  | .allocate => ⟨"set_alat_fp", .noResult, [.env, .i32, .i64, .i32, .i64], 2⟩
  | .invalidate => ⟨"invalidate_alat_fp_reg", .noResult, [.env, .i32], 1⟩
  | .probe => ⟨"speculative_probe", .i64, [.env, .i64, .i32, .i32, .i32, .i32], 2⟩
  | .probePa => ⟨"speculative_probe_pa", .i128, [.env, .i64, .i32, .i32, .i32, .i32], 2⟩
  | .setPa => ⟨"set_alat_pa", .noResult, [.env, .i32, .i64, .i32, .i64, .i64], 2⟩

theorem metadataMatches (host : Host) (h : Helper) :
    metadata host h = IA64HelperEmitters.expectedMetadata (declaration h) := by
  cases host <;> cases h <;> decide

abbrev Publish := Nat → Helper → List Operand → List Operand → List Op

def cPublish (host : Host) (abi : Abi) : Publish := fun site h outputs inputs =>
  (IA64GenericTail.cAppendCall abi site outputs inputs (metadata host h)).map .call

def publish (abi : Abi) : Publish := fun site h outputs inputs =>
  (IA64GenericTail.appendCall abi site outputs inputs
    (IA64HelperEmitters.expectedMetadata (declaration h))).map .call

theorem callsMatch (host : Host) (abi : Abi) : cPublish host abi = publish abi := by
  funext site h outputs inputs
  simp only [cPublish, publish, metadataMatches, IA64GenericTail.callPublication]

abbrev ptr : Operand := ⟨.ptr, .env⟩
abbrev addr : Operand := ⟨.i64, .memoryAddress 0⟩
def i32 (n : BitVec 32) : Operand := ⟨.i32, .i32 n⟩

def loadTarget (l : Load) : Operand := i32 (BitVec.ofNat 32 l.target.val)

def hit : Ref := .atomicOperand 40
def allowed : Ref := .atomicOperand 41
def generation : Ref := .atomicOperand 42
def probeSuccess : Ref := .atomicOperand 43
def physical : Ref := .atomicOperand 44
def lowPart : Ref := .atomicOperand 45
def highPart : Ref := .atomicOperand 46

def i64 (r : Ref) : Operand := ⟨.i64, r⟩

def pairOut (big : Bool) : List Operand :=
  if big then [i64 highPart, i64 lowPart] else [i64 lowPart, i64 highPart]

inductive Kind where
  | extended | single | double | significand
  deriving DecidableEq

def Kind.profile : Kind → FpStorePublication.Kind
  | .extended => .extended
  | .single => .single
  | .double => .double
  | .significand => .significand

-- Each constructor below stands for the named primitive TCG opcode.
-- Bank/cache predicates only select whether the frontend emits those
-- operations. LD/ST offsets denote fields of CPUIA64State.
def tagClearMask (r : Reg) : Word := ~~~oneBit r

def genericClearMask (mask : Word) : Bool := (mask &&& (mask + 1)) == 0

set_option maxRecDepth 4096 in
set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
private theorem tagMaskFacts :
    ∀ r : Reg, tagClearMask r ≠ 0 ∧ tagClearMask r ≠ -1 ∧
      oneBit r ≠ 0 ∧ oneBit r ≠ -1 ∧
      genericClearMask (tagClearMask r) = (r.val % 64 == 63) ∧
      (r.val % 64 = 63 → tagClearMask r = 0x7fffffffffffffff) := by
  decide

-- tcg_gen_andi_i64 emits MOV for zero, elides a self MOVE for all
-- ones, and can emit extract_i64 for a contiguous low mask.
def cClear (o : Options) (r : Reg) (f : FrField) : List Op :=
  let m := tagClearMask r
  let b := r.val / 64
  if m = 0 then [.movLiteralFrTagI64 f b 0]
  else if m = -1 then []
  else if genericClearMask m && o.fill.scalar.extractLow63 then
    [.extractFrTagI64 f b 0 63]
  else [.andFrTagI64 f b m]

def clear (o : Options) (r : Reg) (f : FrField) : List Op :=
  if (r.val % 64 == 63) && o.fill.scalar.extractLow63 then [.extractFrTagI64 f (r.val / 64) 0 63]
  else [.andFrTagI64 f (r.val / 64) (tagClearMask r)]

theorem clearMatches (o : Options) (r : Reg) (f : FrField) : cClear o r f = clear o r f := by
  obtain ⟨zero, ones, _, _, mask, _⟩ := tagMaskFacts r
  simp only [cClear, clear, zero, ones, if_false, mask]

-- The only low-contiguous clear mask is 2^63 - 1, so ctz of its
-- complement supplies the literal length 63 to the generic primitive.
theorem extractClearMask (r : Reg) (selected : genericClearMask (tagClearMask r) = true) :
    (~~~tagClearMask r) = 0x8000000000000000 := by
  obtain ⟨_, _, _, _, contiguous, specific⟩ := tagMaskFacts r
  rw [contiguous] at selected
  rw [specific (beq_iff_eq.mp selected)]
  rfl

-- tcg_gen_ori_i64 uses the same in-place MOV elimination for zero;
-- all ones becomes MOV of a constant. The one-hot masks exclude both.
def cSet (r : Reg) (f : FrField) : List Op :=
  let m := oneBit r
  if m = 0 then []
  else if m = -1 then [.movLiteralFrTagI64 f (r.val / 64) (-1)]
  else [.orFrTagI64 f (r.val / 64) m]

def set (r : Reg) (f : FrField) : List Op :=
  [.orFrTagI64 f (r.val / 64) (oneBit r)]

theorem setMatches (r : Reg) (f : FrField) : cSet r f = set r f := by
  obtain ⟨_, _, zero, ones, _, _⟩ := tagMaskFacts r
  simp only [cSet, set, zero, ones, if_false]

def cOrPsr (high : Bool) : List Op :=
  let mask : Word := 1 <<< (if high then 5 else 4)
  if mask = 0 then [] else if mask = -1 then [.movLiteralPsrI64 (-1)] else [.orPsrI64 mask]

theorem orPsrMatches (high : Bool) : cOrPsr high = [.orPsrI64 (if high then 32 else 16)] := by
  cases high <;> rfl

def tagsWith (unset : FrField → List Op) (assert : FrField → List Op) (mf : Bool → List Op)
    (o : Options) (r : Reg) (isNat isSig : Bool) : List Op :=
  if r.val ≤ 1 then [] else
    let nat := if isNat then assert .nat else unset .nat
    let sig := if isSig then assert .sig ++ assert .intOrigin ++ [.stFrIntValueI64 r]
      else unset .sig ++ unset .intOrigin
    let high := r.val ≥ 32
    let mark := if o.writtenBanks.getLsbD (if high then 1 else 0) then [] else mf high
    nat ++ sig ++ unset .extValid ++ mark ++
      if high && !o.rotatingLive then [.stRotatingLive8I32 1] else []

def cFrTags (o : Options) (r : Reg) (isNat isSig : Bool) : List Op :=
  tagsWith (cClear o r) (cSet r) cOrPsr o r isNat isSig

def frTags (o : Options) (r : Reg) (isNat isSig : Bool) : List Op :=
  tagsWith (clear o r) (set r) (fun high => [.orPsrI64 (if high then 32 else 16)]) o r isNat isSig

theorem frTagsMatches (o : Options) (r : Reg) (isNat isSig : Bool) :
    cFrTags o r isNat isSig = frTags o r isNat isSig := by
  have clear := funext (clearMatches o r)
  have set := funext (setMatches r)
  have psr := funext orPsrMatches
  simp only [cFrTags, frTags, clear, set, psr]

-- tcg_gen_movi_i64 is tcg_gen_mov_i64 from an i64 constant temp.
def cFrWrite (o : Options) (r : Reg) (isNat isSig : Bool) : List Op :=
  if r.val ≤ 1 then [] else .movLiteralFrI64 r 0 :: cFrTags o r isNat isSig

def frWrite (o : Options) (r : Reg) (isNat isSig : Bool) : List Op :=
  if r.val ≤ 1 then [] else .movLiteralFrI64 r 0 :: frTags o r isNat isSig

theorem frWriteMatches (o : Options) (r : Reg) (isNat isSig : Bool) :
    cFrWrite o r isNat isSig = frWrite o r isNat isSig := by
  simp only [cFrWrite, frWrite, frTagsMatches]

def source : Ref := .atomicOperand 47
def magnitude : Ref := .atomicOperand 48
def sign : Ref := .atomicOperand 49
def exponent : Ref := .atomicOperand 50

def imm (n : Word) : Ref := .i64 n

def singleSign (o : Options) : List Op :=
  if o.extractSign then [.extractI64 sign source 31 1]
  else if o.extractLow32 then
    [.extractI64 sign source 0 32, .arithmeticI64 .shr sign sign (imm 31)]
  else if o.andOneImmediate then
    [.arithmeticI64 .shr sign source (imm 31),
     if o.fill.scalar.extractLowBit then .extractI64 sign sign 0 1
     else .arithmeticI64 .band sign sign (imm 1)]
  else [.arithmeticI64 .shl sign source (imm 32), .arithmeticI64 .shr sign sign (imm 63)]

def singleConversion (tags : Options → Reg → Bool → Bool → List Op) (pub : Publish) (site : Nat) (l : Load) (o : Options) : List Op :=
  [if o.extractLow31 then .extractI64 magnitude source 0 31
   else .arithmeticI64 .band magnitude source (imm 0x7fffffff)] ++
  singleSign o ++
  [.arithmeticI64 .shl sign sign (imm 63), .brcond false magnitude 0 .singleZero,
   .arithmeticI64 .shr exponent magnitude (imm 23), .arithmeticI64 .add exponent exponent (imm (-1)),
   .brcondGtu exponent 253 .singleSlow, .arithmeticI64 .shl magnitude magnitude (imm 29),
   .arithmeticI64 .add magnitude magnitude (imm 0x3800000000000000),
   .arithmeticI64 .bor sign sign magnitude, .label .singleZero] ++
  (if l.target.val > 1 then .writeFr l.target sign :: tags o l.target false false else []) ++
  [.branch .singleDone, .label .singleSlow] ++
  pub site .unpackSingle [] [ptr, loadTarget l, i64 source] ++ [.label .singleDone]

def received (tags : Options → Reg → Bool → Bool → List Op) (pub : Publish) (site : Nat) (k : Kind) (l : Load) (o : Options)
    (probe : List ProbeOp) (access : List ScalarPublication.Op) : List Op :=
  if k = .extended then pub site .load [] [ptr, loadTarget l, addr]
  else
    let target := if k = .single || l.target.val ≤ 1 then none else some l.target
    let mem := (probe.map NativeOp.probe ++ access.map (fun op => NativeOp.access (.scalar op))).map (.memory target)
    mem ++ (if k = .single then singleConversion tags pub site l o else tags o l.target false (k == .significand))

def policy (f : Flags) : Word := 0x400000000 ||| if f.speculative then 0x1000000000 else 0

def specQualification (pub : Publish) (site : Nat) (record : Bool) (o : Options)
    (debugSize descriptor : BitVec 32) : List Op :=
  let common := [ptr, addr, i32 0, i32 0, i32 debugSize, i32 descriptor]
  if record then
    pub site .begin [i64 generation] [ptr] ++
      pub (site + 1) .probePa (pairOut o.fill.scalar.plumbing.hostBig) common ++
      [.mov probeSuccess lowPart, .mov physical highPart]
  else pub (site + 1) .probe [i64 probeSuccess] common

def body (pub : Publish) (site : Nat) (l : Load) (f : Flags) (p : Position) (o : Options)
    (sizeBytes debugBytes describe : BitVec 32) (qualify permission transfer failedSpec failedAdv : List Op) : List Op :=
  let n := o.fill.scalar
  let enable := n.native.fullAlat
  let target := loadTarget l
  let size := i32 sizeBytes
  let begin := pub (site + 1) .begin [i64 generation] [ptr]
  let claim := pub (site + 2) .allowed [i64 allowed] [ptr, addr]
  let record := pub (site + 3) .allocate [] [ptr, target, addr, size, i64 generation]
  let invalidate := pub (site + 4) .invalidate [] [ptr, target]
  let upd := fun checked => localOps (writeback n l (if checked then afterBaseCheck n l l.base else n.knownNaT l.base))
  if f.check && enable then
    qualify ++
      pub (site + 5) .lookup [i64 hit] [ptr, target, addr, size, i32 (if f.clear then 1 else 0)] ++
      [.brcond true hit 0 .miss] ++ permission ++ (if f.clear then [] else begin) ++ transfer ++
      (if f.clear then [] else claim ++ [.brcond false allowed 0 .recordDone] ++ record ++ [.label .recordDone]) ++
      [.label .miss] ++ upd true
  else if f.speculative then
    -- The address-NaT check is emitted before the helper restart marker.
    let checkNaT := if l.base = 0 then [] else
      let (read, nat) := readNat n l.base .clearedBaseNaT
      localOps read ++ [.baseNaTBranch nat]
    let data := specQualification pub (site + 6) (f.advanced && enable) o debugBytes describe
    let physRecord := if f.advanced && enable then pub (site + 8) .setPa []
      [ptr, i32 (BitVec.ofNat 32 (l.target.val + 128)), addr, size, i64 generation, i64 physical] else []
    checkNaT ++ localOps (syncIP p) ++ data ++ [.brcond false probeSuccess 0 .failed] ++ transfer ++
      physRecord ++ [.branch .done, .label .failed] ++
      (if f.advanced && enable then invalidate else []) ++ failedSpec ++ [.label .done] ++ upd false
  else if f.advanced then
    qualify ++ permission ++ claim ++ [.brcond false allowed 0 .failed] ++
      (if enable then begin else []) ++ transfer ++ (if enable then record else []) ++
      [.branch .done, .label .failed] ++ (if enable then invalidate else []) ++
      failedAdv ++ [.label .done] ++ upd true
  else qualify ++ permission ++ transfer ++ upd true

def cBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind) (l : Load) (f : Flags) (o : Options) :
    List Op :=
  let n := o.fill.scalar
  let rot := FpStorePublication.cPublish host abi site .rotate [] [ptr]
  let bankFault := IA64GenericTail.cEmitHelper host abi (site + 1) (.raiseException 31 p.address 0 (slotArgument p))
  let fault := fun kind id bytes =>
    cMemoryFault host abi id kind (.memoryAddress 0) bytes (1#64 <<< 34#64) (ipWithSlot p)
  let guards := FpStorePublication.alignmentOps (fault .debug)
    (fault .alignment (site + 5) (FpStorePublication.alignmentDescriptor k.profile))
    p k.profile .address (FpLoadFillPublication.alignOpts o.fill) (site + 3)
  let admission := FpStorePublication.admission rot bankFault p l.target o.fill.enabledBanks
    o.fill.rotationSynced (policy f)
  let nat := cNatCheck host abi (site + 2) p l.base (n.knownNaT l.base)
  let transfer := received cFrTags (cPublish host abi) (site + 6) k l o
    (cProbe host abi (site + 15) n.native.virtualAddress n.native.merced (FpStorePublication.width k.profile) n.native.caps)
    (qemuLd (FpStorePublication.width k.profile) n.plumbing)
  admission.map .fp ++ localOps (snapshots n l) ++ body (cPublish host abi) (site + 6) l f p o
    (FpStorePublication.datum k.profile) (FpStorePublication.naturalAlignment k.profile)
    (FpStorePublication.alignmentDescriptor k.profile) (localOps nat) (guards.map .fp) transfer
    (cFrWrite o l.target true false) (cFrWrite o l.target false (k == .significand))

def bodyIR (abi : Abi) (site : Nat) (p : Position) (k : Kind) (l : Load) (f : Flags) (o : Options) : List Op :=
  let n := o.fill.scalar
  let rot := FpStorePublication.publish abi site .rotate [] [ptr]
  let bankFault := IA64GenericTail.emitHelper abi (site + 1) (.raiseException 31 p.address 0 (slotArgument p))
  let fault := fun kind id bytes =>
    expectedMemoryFault abi id kind (.memoryAddress 0) bytes 0x400000000 (ipWithSlot p)
  let guards := FpStorePublication.alignmentOps (fault .debug)
    (fault .alignment (site + 5) (FpStorePublication.referenceAlignment k.profile))
    p k.profile .address (FpLoadFillPublication.alignOpts o.fill) (site + 3)
  let admission := FpStorePublication.admission rot bankFault p l.target o.fill.enabledBanks
    o.fill.rotationSynced (if f.speculative then 0x1400000000 else 0x400000000)
  let nat := natCheck abi (site + 2) p l.base (n.knownNaT l.base)
  let transfer := received frTags (publish abi) (site + 6) k l o
    (expectedProbe abi (site + 15) n.native.virtualAddress n.native.merced (FpStorePublication.width k.profile) n.native.caps)
    (scalarPlan true (FpStorePublication.width k.profile) n.plumbing)
  admission.map .fp ++ localOps (snapshots n l) ++ body (publish abi) (site + 6) l f p o
    (FpStorePublication.datum k.profile) (FpStorePublication.naturalAlignment k.profile)
    (FpStorePublication.referenceAlignment k.profile) (localOps nat) (guards.map .fp) transfer
    (frWrite o l.target true false) (frWrite o l.target false (k == .significand))

theorem bodyMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (k : Kind) (l : Load) (f : Flags) (o : Options) : cBody host abi site p k l f o = bodyIR abi site p k l f o := by
  have debugCalls : (fun loc value => cMemoryFault host abi loc .debug (.memoryAddress 0)
      value (1#64 <<< 34#64) (ipWithSlot p)) = (fun loc value =>
        expectedMemoryFault abi loc .debug (.memoryAddress 0) value 0x400000000 (ipWithSlot p)) := by
    funext loc value
    exact memoryFaultTyped _ _ _ _ _ _ _ _
  have access : policy f = (if f.speculative then 0x1400000000 else 0x400000000) := by
    cases spec : f.speculative <;> simp [policy, spec] <;> rfl
  have tags : cFrTags = frTags := by
    funext o r n s
    exact frTagsMatches o r n s
  simp only [cBody, bodyIR, FpStorePublication.callsMatch, IA64GenericTail.helperPublication,
    frWriteMatches, tags,
    callsMatch, natCheckMatches, FpStorePublication.alignmentDescriptorMatches, FpStorePublication.referenceAlignment,
    memoryFaultTyped, debugCalls, access, probePublication,
    (genericPublication (FpStorePublication.width k.profile) o.fill.scalar.plumbing).1]
  rfl

end TcgMemory.FpLoadPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation
open FpLoadPublication (Flags Kind)

def fpLoadWidth : Kind → BitVec 2
  | .extended => 0
  | .significand => 1
  | .single => 2
  | .double => 3

def fpLoadWire : Kind → Word → Word → Word → BitVec 2 → Observation
  | .extended => bundleLDFE
  | .significand => bundleLDF8
  | .single => bundleLDFS
  | .double => bundleLDFD

theorem fpLoadDecoder (k : Kind) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.fpLoad (fpLoadWidth k) false) (fpLoadWire k) := by
  cases k
  case extended => exact LDFE_complete
  case single => exact LDFS_complete
  case double => exact LDFD_complete
  case significand => exact LDF8_complete

def legalFpLoad (k : Kind) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.fpLoad (fpLoadWidth k) false)
    s.low s.high s.index

def fpModes (wire : Observation) : Flags :=
  ⟨wire.getLsbD 9, wire.getLsbD 8, wire.getLsbD 7, wire.getLsbD 6⟩

def sdModes (r : Slot) : Flags :=
  let row := r.extractLsb' 32 4
  ⟨row == 1 || row == 3, row == 2 || row == 3, row == 8 || row == 9, row == 8⟩

private theorem fpModePacked (formWidth : BitVec 2) (r : Slot) (ip : Word) (index : BitVec 8) :
    fpModes (aRecord (.fpLoad formWidth false) mUnit r ip index) = sdModes r := by
  unfold fpModes sdModes
  have bits (b : Nat) (localBit : b < 194) :=
    recordLowBit (.fpLoad formWidth false) r ip index b localBit
  rw [bits 9 (by decide), bits 8 (by decide), bits 7 (by decide), bits 6 (by decide)]
  have fields :
      let t := aRecordTail (.fpLoad formWidth false) r
      let x := r.extractLsb' 32 4
      t.getLsbD 9 = (x == 1 || x == 3) ∧ t.getLsbD 8 = (x == 2 || x == 3) ∧
      t.getLsbD 7 = (x == 8 || x == 9) ∧ t.getLsbD 6 = (x == 8) := by
    simp only [aRecordTail, fpLoadAttributes, BitVec.getLsbD_append]
    bv_decide
  obtain ⟨spec, advanced, check, clear⟩ := fields
  rw [spec, advanced, check, clear]

set_option maxHeartbeats 3000000 in
set_option exponentiation.threshold 1024 in
theorem fpLoadSelected (k : Kind) (s : SlotInput) (legal : legalFpLoad k s) :
    let wire := Encoded.fpLoadWire k s.low s.high s.address s.index
    wire.getLsbD 394 = true ∧ recordLoadVariant .w8 wire = expectedFpFill (raw s) ∧
      fpModes wire = sdModes (raw s) := by
  dsimp
  have bound := fpLoadDecoder k s.low s.high s.address s.index
  refine ⟨bound.2.mpr legal, ?_⟩
  rw [bound.1]
  obtain ⟨t, n, u, bits⟩ := legal
  have unit : templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (templateBits s.low) s.index = mUnit := u
  unfold aBundle aOpcode
  rw [if_pos (And.intro t n), if_pos (And.intro u bits), unit]
  exact ⟨fpLoadRecord _ _ _ _ _, fpModePacked _ _ _ _⟩

end TcgMemory.Encoded

namespace TcgMemory.FpLoadPublication

open ScalarPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication TbContext)

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind) (l : Load) (f : Flags)
    (o : Options) (cache : FrameCache) : Bool × List Op :=
  let known := o.fill.scalar.knownPredicate
  let base := if updated l.update then
    (cFrame host abi site p l.base .frameBase (known == some true) cache).1 else []
  FpStorePublication.qualifyPlacement Op.scalar l.qp known (l.target.val ≤ 1)
    (localOps (cIllegal host abi site p)) (localOps base ++ cBody host abi (site + 1) p k l f o)

def issueIR (abi : Abi) (site : Nat) (p : Position) (k : Kind) (l : Load) (f : Flags)
    (o : Options) (cache : FrameCache) : Bool × List Op :=
  let known := o.fill.scalar.knownPredicate
  let base := if updated l.update then
    (frame abi site p l.base .frameBase (known == some true) cache).1 else []
  FpStorePublication.qualifyPlacement Op.scalar l.qp known (l.target.val < 2)
    (localOps (illegal abi site p)) (localOps base ++ bodyIR abi (site + 1) p k l f o)

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (k : Kind) (l : Load) (f : Flags)
    (o : Options) (cache : FrameCache) :
    cIssue host abi site p k l f o cache = issueIR abi site p k l f o cache := by
  have reg : (l.target.val ≤ 1) = (l.target.val < 2) := by
    apply propext
    omega
  simp only [cIssue, issueIR, frameMatches, bodyMatches, illegalMatches, reg]

def options (s : Encoded.SlotInput) (c : IA64Add.Context) (z o : Word) (opts : Options) : Options :=
  {opts with fill := FpLoadFillPublication.options s c z o opts.fill}

inductive SlotOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | body (op : Op)
  deriving DecidableEq

def cFpLoadSlot (host : Host) (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : Option (List SlotOp) :=
  let wire := Encoded.fpLoadWire k s.low s.high s.address s.index
  if wire.getLsbD 394 then
    let l := Encoded.recordLoadVariant .w8 wire
    let f := Encoded.fpModes wire
    let c := lookupContext s ctx ri true
    let slot := slotRI s.index
    let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
    let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
    let body := cIssue host abi (site + 5) (positionOf s) k l f (options s c z o opts) cache
    let post := if body.1 then IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext else []
    some ((IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++ body.2.map .body ++ post.map .control)
  else none

def fpLoadSlotIR (abi : Abi) (site : Nat) (k : Kind) (s : Encoded.SlotInput) (state : IA64Slot.State)
    (ctx : IA64Add.Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word) : List SlotOp :=
  let l := Encoded.expectedFpFill (Encoded.raw s)
  let f := Encoded.sdModes (Encoded.raw s)
  let c := lookupContext s ctx ri false
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let body := issueIR abi (site + 5) (positionOf s) k l f (options s c z o opts) cache
  let post := if body.1 then IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext else []
  (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++ body.2.map .body ++ post.map .control

theorem wholeFpLoad (k : Kind) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : IA64Add.Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : Options) (cache : FrameCache) (tb : TbContext) (pcNext : Word)
    (legal : Encoded.legalFpLoad k s) (_abi64 : abi.pointer64 = true) :
    cFpLoadSlot host abi site k s state ctx ri z o opts cache tb pcNext =
      some (fpLoadSlotIR abi site k s state ctx ri z o opts cache tb pcNext) := by
  obtain ⟨selected, params, flags⟩ := Encoded.fpLoadSelected k s legal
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
  simp only [cFpLoadSlot, fpLoadSlotIR, selected, if_true, params, flags, context, issueMatches,
    IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication, IA64FenceEmission.Stream.postMatches]
  rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

abbrev ldfePublication := wholeFpLoad .extended
abbrev ldfsPublication := wholeFpLoad .single
abbrev ldfdPublication := wholeFpLoad .double
abbrev ldf8Publication := wholeFpLoad .significand

end TcgMemory.FpLoadPublication
