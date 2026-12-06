/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace StatusRegisterWriteEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Flags GenericIR Label LinearOp Op)
open NativeTransferEmission (Options checkPrivilege checkVirtualization checkNaT grSource grReference)
open IA64GenericBookkeeping (TcgValue andIR)
open IA64GenericTail (Abi Ref Operand Operation)
open IA64Slot (emitRI emitDebug emitSnapshot emitSuccess emitAdvance emitGroupAtExit)

set_option maxHeartbeats 4500000
set_option maxRecDepth 16384

inductive Kind where | setMask | resetMask | mov
  deriving DecidableEq

def format : Kind → Form
  | .setMask => .mSystem 0 6 .mask
  | .resetMask => .mSystem 0 7 .mask
  | .mov => .mSystem 1 45 (.toStatus true)

def decode : Kind → Word → Word → Word → BitVec 2 → Observation
  | .setMask => bundleSSM
  | .resetMask => bundleRSM
  | .mov => bundleMOV_GRPSR

theorem decodeContract (k : Kind) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) (decode k) := by
  cases k
  · exact SSM_complete
  · exact RSM_complete
  · exact MOV_GRPSR_complete

def cAllowed (f : Options) : Kind → Word
  | .setMask | .resetMask => 0x3e ||| (0x7 <<< 13) ||| (0x7f <<< 17)
  | .mov => 0x3fff00000000 ||| 0x3e ||| (0x7 <<< 13) ||| (0x7ff <<< 17) |||
      (if f.virtualization then 1 <<< 46 else 0)

def allowed (f : Options) : Kind → Word
  | .setMask | .resetMask => 0xfee03e
  | .mov => if f.virtualization then 0x7fff0ffee03e else 0x3fff0ffee03e

theorem allowedPublication (f : Options) (k : Kind) : cAllowed f k = allowed f k := by
  cases k <;> cases h : f.virtualization <;> simp [cAllowed, allowed, h] <;> decide

def value (k : Kind) (i : IA64Tcg.Slot) : TcgValue Label :=
  if k = .mov then grSource i.dst else .literal i.imm

def source (k : Kind) (i : IA64Tcg.Slot) : Ref :=
  if k = .mov then grReference i.dst else .i64 i.imm

def cWrite (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (k : Kind) (i : IA64Tcg.Slot) : List Operation :=
  let wrapper := match k with
    | .setMask => IA64HelperEmitters.compiled_ssm host
    | .resetMask => IA64HelperEmitters.compiled_rsm host
    | .mov => IA64HelperEmitters.compiled_mov_psr_write host
  let handles := [Ref.env, source k i, .i32 (if i.imm = 0 then 0 else 1)]
  let op := fun entry : IA64HelperEmitters.Operand =>
    Operand.mk entry.conversion (handles[entry.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map op).toList
    (wrapper.inputs.map op) wrapper.metadata

def write (abi : Abi) (site : Nat) (k : Kind) (i : IA64Tcg.Slot) : List Operation :=
  let args := [Operand.mk .ptr .env, ⟨.i64, source k i⟩]
  match k with
  | .setMask => IA64GenericTail.appendCall abi site [] args
    ⟨"helper_info_ssm", "helper_ssm", "void (CPUArchState *, uint64_t)", "ssm", 304, 0⟩
  | .resetMask => IA64GenericTail.appendCall abi site [] args
    ⟨"helper_info_rsm", "helper_rsm", "void (CPUArchState *, uint64_t)", "rsm", 304, 0⟩
  | .mov => IA64GenericTail.appendCall abi site []
    (args ++ [⟨.i32, .i32 (if i.imm = 0 then 0 else 1)⟩])
    ⟨"helper_info_mov_psr_write", "helper_mov_psr_write", "void (CPUArchState *, uint64_t, uint32_t)",
      "mov_psr_write", 1328, 0⟩

theorem writePublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (k : Kind) (i : IA64Tcg.Slot) : cWrite host abi site k i = write abi site k i := by
  cases host <;> cases k <;> simp only [cWrite, IA64GenericTail.callPublication] <;> rfl

def reserve (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (site : Nat) (k : Kind) (i : IA64Tcg.Slot) (mask : Word) : List GenericIR :=
  let temp := TcgValue.guard Label.systemReservedGood
  andIR temp (value k i) (~~~mask) ++
    [.brcondI64 false temp 0 .systemReservedGood, .stI64 (.literal 0x30) .isr] ++
    IA64GenericBookkeeping.moveIR .ip (.literal i.ip) ++
    issue site (.raiseException 27 i.ip i.raw (BitVec.ofNat 32 i.ri.val)) ++
    [.setLabel .systemReservedGood]

def emitBody (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (f : Options) (site : Nat) (k : Kind) (i : IA64Tcg.Slot)
    (mask : Word) (nat : Option Bool) (call : List Operation) : List GenericIR :=
  checkPrivilege issue f site i ++
    (if k = .mov then checkNaT issue (site + 1) i nat else []) ++
    reserve issue (site + 2) k i mask ++ checkVirtualization issue f (site + 3) i ++ call.map .generic

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat) (k : Kind)
    (i : IA64Tcg.Slot) : List GenericIR :=
  emitBody (NativeTransferEmission.cHelper host f) f site k i (cAllowed f k)
    (NativeTransferEmission.cKnownNat f i.dst) (cWrite host f.abi (site + 4) k i)

def body (f : Options) (site : Nat) (k : Kind) (i : IA64Tcg.Slot) : List GenericIR :=
  emitBody (NativeTransferEmission.helper f) f site k i (allowed f k)
    (NativeTransferEmission.knownNat f i.dst) (write f.abi (site + 4) k i)

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat) (k : Kind)
    (i : IA64Tcg.Slot) : cBody host f site k i = body f site k i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, body, issue, allowedPublication, NativeTransferEmission.knownNat_matches, writePublication]

def cICChange (k : Kind) (i : IA64Tcg.Slot) : Bool :=
  decide (k = .mov) || i.imm &&& 0x2000 != 0

def icChange (k : Kind) (i : IA64Tcg.Slot) : Bool :=
  decide (k = .mov) || i.imm.getLsbD 13

theorem icChangePublication (k : Kind) (i : IA64Tcg.Slot) : cICChange k i = icChange k i := by
  have bit : (i.imm &&& 0x2000 != 0) = i.imm.getLsbD 13 := by
    generalize i.imm = mask
    bv_decide
  unfold cICChange icChange
  rw [bit]

def nextIC (old : Option Bool) (k : Kind) (changes : Bool) (i : IA64Tcg.Slot)
    (fact : Option Bool) : Option Bool :=
  if fact = some false || !changes then old
  else if k = .mov then none
  else
    let enabled := k == .setMask
    if i.qp = 0 || fact == some true || old == some enabled then some enabled else none

def recordsIipa (input : Bool) (alreadyTracks : Bool) (changed : Bool)
    (k : Kind) (fact : Option Bool) : Bool :=
  input && (alreadyTracks || (fact != some false && changed && (k == .mov || k == .setMask)))

def saved (active changes : Bool) : Bool := active && changes

def emitProgram (flags : Flags) (recordInput alreadyTracks : Bool) (k : Kind) (i : IA64Tcg.Slot)
    (stop : Bool) (qualifier : Option Bool) (changes : Bool) (bodyCode nativeCode : List Op) : List Op :=
  let c := flags.context
  let slot := IA64Add.realSlot i.ri
  let next := IA64Slot.SDM.successor i.ip slot false
  let active := qualifier != some false
  let knownRi := if active && k == .mov then none else some slot.number
  let ic := nextIC c.knownIC k changes i qualifier
  let record := recordsIipa recordInput alreadyTracks changes k qualifier
  [.control (emitRI c.knownRI slot.number), .control (emitDebug c.debugDynamic c.debugFlag ⟨i.ip, slot.number⟩)] ++
    (if saved active changes then [.control emitSnapshot] else []) ++
    (if c.trackSuppression then [.storeSuppressionMaskFromPsr] else []) ++ bodyCode ++
    [.control (emitSuccess ic record c.trackSuppression i.ip)] ++ nativeCode ++
    [.control (emitAdvance knownRi i.ip slot false)] ++
    (if c.trackSuppression then [.control (emitGroupAtExit stop), .storeFaultSlot (next.slot.setWidth 32),
      if flags.irqDefer then .exitTbNullZero else .lookupAndGotoPtr] else [])

def cProgram (flags : Flags) (recordInput alreadyTracks : Bool) (k : Kind)
    (i : IA64Tcg.Slot) (stop : Bool) : List Op :=
  let c := flags.context
  let slot := IA64Add.realSlot i.ri
  let ignored : IA64Slot.State := ⟨0, 0, 0, 0, 0, false⟩
  let native := IA64Slot.emitNative ignored false c.trapDynamic c.singleStepFlag
    c.virtualAddress c.vaImplemented c.paImplemented i.ip slot false
  emitProgram flags recordInput alreadyTracks k i stop
    (NativeRegisterEmission.cFact flags.zero flags.one i.qp) (cICChange k i)
    (NativeRegisterEmission.cI24Body i flags.zero flags.one) (NativeRegisterEmission.completionOp native)

def nativeProgram (flags : Flags) (i : IA64Tcg.Slot) : List Op :=
  let c := flags.context
  let slot := IA64Add.realSlot i.ri
  let next := IA64Slot.SDM.successor i.ip slot false
  if c.trapDynamic || c.singleStepFlag || !(if c.virtualAddress then c.vaImplemented else c.paImplemented) then
    [.call (.checkNativeTraps next.bundle i.ip ((4 * slot.number + next.slot).setWidth 32) 0 0 .cpuPsr)]
  else []

def program (flags : Flags) (recordInput alreadyTracks : Bool) (k : Kind)
    (i : IA64Tcg.Slot) (stop : Bool) : List Op :=
  let qualifier := NativeRegisterEmission.specFact flags.zero flags.one i.qp
  emitProgram flags recordInput alreadyTracks k i stop qualifier (icChange k i)
    (NativeRegisterEmission.i24Body i.qp i.imm qualifier) (nativeProgram flags i)

theorem nativeProgramPublication (flags : Flags) (i : IA64Tcg.Slot) :
    let c := flags.context
    let slot := IA64Add.realSlot i.ri
    NativeRegisterEmission.completionOp (IA64Slot.emitNative ⟨0, 0, 0, 0, 0, false⟩ false
      c.trapDynamic c.singleStepFlag c.virtualAddress c.vaImplemented c.paImplemented i.ip slot false) =
      nativeProgram flags i := by
  dsimp only [nativeProgram]
  generalize IA64Add.realSlot i.ri = s
  by_cases gate : (flags.context.trapDynamic || flags.context.singleStepFlag ||
      !(if flags.context.virtualAddress then flags.context.vaImplemented else flags.context.paImplemented)) = true
  · cases s <;> simp only [IA64Slot.emitNative, gate, if_true] <;> rfl
  · simp only [IA64Slot.emitNative, gate, if_false, NativeRegisterEmission.completionOp, Bool.false_eq_true]


theorem programPublication (flags : Flags) (recordInput alreadyTracks : Bool) (k : Kind)
    (i : IA64Tcg.Slot) (stop : Bool) :
    cProgram flags recordInput alreadyTracks k i stop = program flags recordInput alreadyTracks k i stop := by
  simp only [cProgram, program, NativeRegisterEmission.cachedQualifier_matches,
    icChangePublication, NativeRegisterEmission.i24Body_matches]
  rw [nativeProgramPublication flags i]

def nativeLower (call : Ref → List Operation) (site : Nat) (useSaved : Bool) : List GenericIR :=
  (if useSaved then [.ldI64 (.savedTrapPsr site) .savedPsr] else []) ++
    (call (if useSaved then .savedTrapPsr site else .cpuPsr)).map .generic

def cLower (host : IA64HelperEmitters.Host) (f : Options) (k : Kind)
    (i : IA64Tcg.Slot) (useSaved : Bool) (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  let site := 16 * site
  match op with
  | .call (.writePr ..) => some (cBody host f site k i)
  | .call (.checkNativeTraps dest src slots conditions isr _) =>
      some (nativeLower (fun psr => IA64GenericTail.cEmitNativeRefs host f.abi site (.i64 dest) psr
        src slots conditions isr) site useSaved)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions site op

def lower (f : Options) (k : Kind) (i : IA64Tcg.Slot) (useSaved : Bool)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  let site := 16 * site
  match op with
  | .call (.writePr ..) => some (body f site k i)
  | .call (.checkNativeTraps dest src slots conditions isr _) =>
      some (nativeLower (fun psr => IA64GenericTail.emitNativeRefs f.abi site (.i64 dest) psr
        src slots conditions isr) site useSaved)
  | _ => NativeRegisterEmission.lower f.toGenericOptions site op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options) (k : Kind) (i : IA64Tcg.Slot)
    (useSaved : Bool) (site : Nat) (op : LinearOp) :
    cLower host f k i useSaved site op = lower f k i useSaved site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, bodyPublication, IA64GenericTail.nativeRefsPublication,
    NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (recordInput alreadyTracks : Bool) (k : Kind) (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  let useSaved := saved (NativeRegisterEmission.cFact flags.zero flags.one i.qp != some false) (cICChange k i)
  NativeRegisterEmission.publish (cLower host f k i useSaved) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (cProgram flags recordInput alreadyTracks k i stop))

def slot (f : Options) (flags : Flags) (recordInput alreadyTracks : Bool) (k : Kind)
    (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  let useSaved := saved (NativeRegisterEmission.specFact flags.zero flags.one i.qp != some false) (icChange k i)
  NativeRegisterEmission.publish (lower f k i useSaved) 0
    (NativeRegisterEmission.linear 0x28e000000000 (program flags recordInput alreadyTracks k i stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (recordInput alreadyTracks : Bool) (k : Kind) (i : IA64Tcg.Slot) (stop : Bool) :
    cSlot host f flags recordInput alreadyTracks k i stop = slot f flags recordInput alreadyTracks k i stop := by
  have lowered := fun b => funext (fun site => funext (fun op => lowerPublication host f k i b site op))
  simp [cSlot, slot, NativeRegisterEmission.cachedQualifier_matches, icChangePublication,
    programPublication, lowered]
  rfl

private theorem lowerSupported (f : Options) (k : Kind) (i : IA64Tcg.Slot) (useSaved : Bool)
    (site : Nat) (op : LinearOp) (ok : NativeRegisterEmission.Supported op) :
    (lower f k i useSaved site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (16 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (f : Options) (k : Kind) (i : IA64Tcg.Slot) (useSaved : Bool)
    (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower f k i useSaved) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f k i useSaved site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f k i useSaved site hd <;>
      cases t : NativeRegisterEmission.publish (lower f k i useSaved) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

open NativeRegisterEmission
theorem slotTotal (f : Options) (flags : Flags) (recordInput alreadyTracks : Bool)
    (k : Kind) (i : IA64Tcg.Slot) (stop : Bool) :
    (slot f flags recordInput alreadyTracks k i stop).isSome = true := by
  let c := flags.context
  let real := IA64Add.realSlot i.ri
  let fact := NativeRegisterEmission.specFact flags.zero flags.one i.qp
  let keep := c.trackSuppression
  have pre : SupportedOps [.control (emitRI c.knownRI real.number),
      .control (emitDebug c.debugDynamic c.debugFlag ⟨i.ip, real.number⟩)] := by
    intro op mem atOp raw selected
    simp [List.mem_cons] at mem
    rcases mem with rfl | rfl
    · exact knownSupported _ _ atOp [] raw selected
    · exact debugSupported _ _ _ atOp [] raw selected
  have save : SupportedOps (if saved (fact != some false) (icChange k i) then [.control emitSnapshot] else []) := by
    split
    · intro op mem atOp raw selected options site
      simp only [List.mem_singleton] at mem
      subst op
      simp [linearOne, IA64Slot.emitSnapshot, linearEffect] at selected
      subst raw
      rfl
    · simp [SupportedOps]
  have track : SupportedOps (if keep then [.storeSuppressionMaskFromPsr] else []) := by
    intro op mem atOp raw selected options site
    split at mem <;> simp_all [linearOne] <;> rfl
  have completed : SupportedOps (nativeProgram flags i) := by
    intro op mem atOp raw selected options site
    dsimp only [nativeProgram] at mem
    split at mem <;> simp_all [linearOne] <;> rfl
  have footer : SupportedOps (if keep then [.control (emitGroupAtExit stop),
      .storeFaultSlot ((IA64Slot.SDM.successor i.ip real false).slot.setWidth 32),
      if flags.irqDefer then .exitTbNullZero else .lookupAndGotoPtr] else []) := by
    intro op mem atOp raw selected options site
    split at mem <;> simp [List.mem_cons] at mem
    rcases mem with rfl | rfl | rfl
    · exact groupSupported stop atOp [] raw selected options site
    · simp [linearOne] at selected
      subst raw
      rfl
    · cases defer : flags.irqDefer <;> simp [defer, linearOne] at selected <;> subst raw <;> rfl
  have safe : SupportedOps (program flags recordInput alreadyTracks k i stop) := by
    simp only [program, emitProgram, supportedAppend]
    exact ⟨⟨⟨⟨⟨⟨⟨pre, save⟩, track⟩, supportedBody _ _ _⟩,
      supportedControl _ (successSupported _ _ _ _)⟩, completed⟩,
      supportedControl _ (advanceSupported _ _ _)⟩, footer⟩
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  exact safe op (List.fst_mem_of_mem_zipIdx item) atOp raw selected

def rawMask (k : Kind) (raw : Slot) : Word :=
  if k = .mov then 1 else UserMaskImmediateEmission.rawMask raw

def rawOperands (k : Kind) (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  ⟨(if k = .mov then (raw.extractLsb' 13 7).toFin else 0), 0, 0, (raw.extractLsb' 0 6).toFin,
    rawMask k raw, ip, Fin.ofNat' 3 index.toNat, raw.zeroExtend 64, false, false, false, false⟩

def decoded (wire : Observation) : IA64Tcg.Slot :=
  {IA64Add.projectedADD wire with imm := wire.extractLsb' 82 64}

private def maskTail (mask : Word) : BitVec 194 :=
  (0 : BitVec 8) ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++
    (0 : BitVec 8) ++ (0 : BitVec 8) ++ mask ++ 0#32 ++ (0 : BitVec 32) ++
    0#1 ++ (0 : BitVec 1) ++ (0 : BitVec 1) ++ (0 : BitVec 1) ++ (0 : BitVec 1) ++
    (0 : BitVec 1) ++ (0 : BitVec 1) ++ (0 : BitVec 1) ++ (0 : BitVec 4) ++
    0#4 ++ 1#1 ++ 0#1

theorem recordPublication (k : Kind) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) : decoded (aRecord (format k) u raw ip (index.zeroExtend 8)) =
      rawOperands k raw ip index := by
  let dest := if k = .mov then reg raw 13 7 else 0#8
  have packedRecord : aRecord (format k) u raw ip (index.zeroExtend 8) =
      1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
      reg raw 0 6 ++ dest ++ 0#8 ++ 0#8 ++ maskTail (rawMask k raw) := by cases k <;> rfl
  have recordFields (mask : Word) (d : BitVec 8) :
      let wire := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
        reg raw 0 6 ++ d ++ 0#8 ++ 0#8 ++ maskTail mask
      wire.extractLsb' 210 7 = d.extractLsb' 0 7 ∧
      wire.extractLsb' 202 7 = 0 ∧ wire.extractLsb' 194 7 = 0 ∧
      wire.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧ wire.extractLsb' 234 64 = ip ∧
      wire.extractLsb' 226 2 = index ∧ wire.extractLsb' 298 64 = raw.zeroExtend 64 ∧
      wire.extractLsb' 82 64 = mask := by
    dsimp only [reg, maskTail]
    bv_decide
  have num : dest.extractLsb' 0 7 = if k = .mov then raw.extractLsb' 13 7 else 0 := by
    cases k <;> simp [dest, reg] <;> bv_decide
  rw [packedRecord]
  dsimp only [decoded, IA64Add.projectedADD, rawOperands, IA64Add.wireRI]
  rcases recordFields (rawMask k raw) dest with ⟨r1, r2, r3, qp, loc, ri, bits, immediate⟩
  rw [r1, r2, r3, qp, loc, ri, bits, immediate, num]
  cases k <;> rfl

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (recordInput alreadyTracks : Bool) (k : Kind) (low high ip : Word) (index : BitVec 2) :
    Option (List GenericIR) :=
  let wire := decode k low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags recordInput alreadyTracks k (decoded wire) (cStop (templateBits low) index)
  else none

def Contract (k : Kind) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (recordInput alreadyTracks : Bool)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags recordInput alreadyTracks k low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags recordInput alreadyTracks k (rawOperands k (slotBits low high index) ip index)
      (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (format k) low high index → actual.isSome = true)

theorem bundlePublication (k : Kind) : Contract k := by
  intro host f flags recordInput alreadyTracks low high ip index
  obtain ⟨wire, present⟩ := decodeContract k low high ip index
  rw [← wire]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format k) low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : decoded (decode k low high ip index) =
        rawOperands k (slotBits low high index) ip index := by
      rw [wire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands]
    rw [slotPublication]
    exact ⟨rfl, fun _ => slotTotal _ _ _ _ _ _ _⟩
  · have dead : (decode k low high ip index).getLsbD 394 = false := by
      cases live : (decode k low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

theorem setPublication : Contract .setMask := bundlePublication .setMask
theorem resetPublication : Contract .resetMask := bundlePublication .resetMask
theorem movePublication : Contract .mov := bundlePublication .mov

end StatusRegisterWriteEmission
