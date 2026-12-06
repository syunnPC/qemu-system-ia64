/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace NativeRegisterEmission

open IA64Slot (Effect Slot State NativeRequest)
open IA64Add (Context realSlot)
open FullDecodeSpec FullDecodeImplementation
set_option linter.unusedVariables false

inductive Label where
  | predicateEnd
  | frameGood | natGood | privilegeGood | virtualGood
  | breakResumed | breakContinue | breakArchitected
  | psrIcGood | indexGood
  | writeValueNatGood | systemReservedGood
  | userMaskNext | userMaskInput | userMaskDone | userMaskOldUP | immediateUserMask
  | systemIndex32 (site : Nat)
  | controlEnd (op : Nat) (path : List Bool)
  deriving DecidableEq

inductive TrapPsr where
  | cpuPsr
  deriving DecidableEq

-- Every constructor records the width of each immediate argument. Calls
-- take the environment as their first argument, as declared in helper.h.
inductive Call where
  | writePr (value mask : BitVec 64)
  | instructionDebug (ip : BitVec 64) (slot : BitVec 32)
  | clearPsrFaultSuppression
  | checkNativeTraps (target source : BitVec 64) (slots conditions : BitVec 32)
      (baseIsr : BitVec 64) (priorPsr : TrapPsr)
  deriving DecidableEq

inductive Op where
  | control (effect : Effect)
  | storeSuppressionMaskFromPsr
  | branchPrEqZero (qp : Fin 64) (target : Label)
  | bind (label : Label)
  | call (helper : Call)
  | storeFaultSlot (ri : BitVec 32)
  | exitTbNullZero
  | lookupAndGotoPtr

-- The control algebra describes typed TCG writes and branches, with
-- symbolic field offsets. A native completion request uses the live
-- cpu_psr TCG global as its final i64 argument.
def completionOp (effect : Effect) : List Op :=
  match effect with
  | .native req => [.call (.checkNativeTraps req.target.bundle req.source.bundle
      (req.packedSlots.setWidth 32) (req.conditions.setWidth 32) req.syndrome .cpuPsr)]
  | _ => []

def cFact (zero one : Word) (qp : Fin 64) : Option Bool :=
  if zero &&& (1 <<< qp.val) != 0 then some false
  else if one &&& (1 <<< qp.val) != 0 then some true else none

def specFact (zero one : Word) (qp : Fin 64) : Option Bool :=
  if zero.getLsbD qp.val then some false
  else if one.getLsbD qp.val then some true else none

theorem mask_reads_bit (mask : Word) (p : Fin 64) :
    (mask &&& (1 <<< p.val) != 0) = mask.getLsbD p.val := by
  change (mask &&& BitVec.twoPow 64 p.val != 0) = mask.getLsbD p.val
  have one : BitVec.twoPow 64 p.val ≠ 0 := by
    intro zero
    have h := congrArg (fun x : BitVec 64 => x.getLsbD p.val) zero
    simp [BitVec.getLsbD_twoPow, p.isLt] at h
  rw [BitVec.and_twoPow]
  cases h : mask.getLsbD p.val
  · simp
  · simpa only [if_true, bne_iff_ne] using one

theorem cachedQualifier_matches (zero one : Word) (qp : Fin 64) :
    cFact zero one qp = specFact zero one qp := by
  simp only [cFact, specFact, mask_reads_bit]

def cI24Body (i : IA64Tcg.Slot) (zero one : Word) : List Op :=
  let fact := cFact zero one i.qp
  if fact = some false then []
  else
    let call := Op.call (.writePr i.imm cI24WriteMask)
    if i.qp = 0 || fact == some true then [call]
    else [.branchPrEqZero i.qp .predicateEnd, call, .bind .predicateEnd]

def i24Body (qp : Fin 64) (immediate : Word) (fact : Option Bool) : List Op :=
  match fact with
  | some false => []
  | some true => [.call (.writePr immediate 0xffffffffffff0000)]
  | none => if qp = 0 then [.call (.writePr immediate 0xffffffffffff0000)]
    else [.branchPrEqZero qp .predicateEnd, .call (.writePr immediate 0xffffffffffff0000),
      .bind .predicateEnd]

theorem i24Body_matches (i : IA64Tcg.Slot) (zero one : Word) :
    cI24Body i zero one = i24Body i.qp i.imm (specFact zero one i.qp) := by
  have mask : cI24WriteMask = 0xffffffffffff0000 := by decide
  rw [cI24Body, cachedQualifier_matches, mask]
  cases specFact zero one i.qp with
  | none => by_cases p0 : i.qp = 0 <;> simp [i24Body, p0]
  | some fact => cases fact <;> simp [i24Body]

structure Flags where
  context : Context
  zero : Word
  one : Word
  irqDefer : Bool

def cI24Slot (i : IA64Tcg.Slot) (flags : Flags) (stop : Bool) : List Op :=
  let c := flags.context
  let slot := realSlot i.ri
  let debugRequest : IA64Slot.Address := ⟨i.ip, slot.number⟩
  let ignored : State := ⟨0, 0, 0, 0, 0, false⟩
  let native := IA64Slot.emitNative ignored false c.trapDynamic c.singleStepFlag
    c.virtualAddress c.vaImplemented c.paImplemented i.ip slot false
  [.control (IA64Slot.emitRI c.knownRI slot.number),
    .control (IA64Slot.emitDebug c.debugDynamic c.debugFlag debugRequest)] ++
  (if c.trackSuppression then [.storeSuppressionMaskFromPsr] else []) ++
  cI24Body i flags.zero flags.one ++
  [.control (IA64Slot.emitSuccess c.knownIC c.record c.trackSuppression i.ip)] ++
  completionOp native ++
  [.control (IA64Slot.emitAdvance (some slot.number) i.ip slot false)] ++
  (if c.trackSuppression then
    [.control (IA64Slot.emitGroupAtExit stop),
     .storeFaultSlot ((if slot.number = 2 then 0 else slot.number + 1).setWidth 32),
     if flags.irqDefer then .exitTbNullZero else .lookupAndGotoPtr] else [])

def i24SlotIR (i : IA64Tcg.Slot) (flags : Flags) (stop : Bool) : List Op :=
  let c := flags.context
  let slot := realSlot i.ri
  let next := IA64Slot.SDM.successor i.ip slot false
  [.control (IA64Slot.emitRI c.knownRI slot.number),
    .control (IA64Slot.emitDebug c.debugDynamic c.debugFlag ⟨i.ip, slot.number⟩)] ++
  (if c.trackSuppression then [.storeSuppressionMaskFromPsr] else []) ++
  i24Body i.qp i.imm (specFact flags.zero flags.one i.qp) ++
  [.control (IA64Slot.emitSuccess c.knownIC c.record c.trackSuppression i.ip)] ++
  (if c.trapDynamic || c.singleStepFlag ||
      !(if c.virtualAddress then c.vaImplemented else c.paImplemented) then
    [.call (.checkNativeTraps next.bundle i.ip ((4 * slot.number + next.slot).setWidth 32) 0 0 .cpuPsr)]
    else []) ++
  [.control (IA64Slot.emitAdvance (some slot.number) i.ip slot false)] ++
  (if c.trackSuppression then [.control (IA64Slot.emitGroupAtExit stop),
    .storeFaultSlot (next.slot.setWidth 32),
    if flags.irqDefer then .exitTbNullZero else .lookupAndGotoPtr] else [])

theorem i24Slot_matches (i : IA64Tcg.Slot) (flags : Flags) (stop : Bool) :
    cI24Slot i flags stop = i24SlotIR i flags stop := by
  let s := realSlot i.ri
  have h : completionOp (IA64Slot.emitNative ⟨0, 0, 0, 0, 0, false⟩ false
      flags.context.trapDynamic flags.context.singleStepFlag flags.context.virtualAddress
      flags.context.vaImplemented flags.context.paImplemented i.ip s false) =
    (if flags.context.trapDynamic || flags.context.singleStepFlag ||
      !(if flags.context.virtualAddress then flags.context.vaImplemented else flags.context.paImplemented) then
      [.call (.checkNativeTraps (IA64Slot.SDM.successor i.ip s false).bundle i.ip
        ((4 * s.number + (IA64Slot.SDM.successor i.ip s false).slot).setWidth 32) 0 0 .cpuPsr)] else []) := by
    by_cases gate : (flags.context.trapDynamic || flags.context.singleStepFlag ||
      !(if flags.context.virtualAddress then flags.context.vaImplemented else flags.context.paImplemented)) = true
    · cases s <;> simp only [IA64Slot.emitNative, gate, if_true] <;> rfl
    · simp only [IA64Slot.emitNative, gate, if_false, completionOp, Bool.false_eq_true]
  have next : ((if s.number = 2 then 0 else s.number + 1).setWidth 32) =
      (IA64Slot.SDM.successor i.ip s false).slot.setWidth 32 := by cases s <;> rfl
  simp only [cI24Slot, i24SlotIR, i24Body_matches]
  rw [h, next]

def cI24BundleIR (low high ip : Word) (index : BitVec 2) (flags : Flags) :
    Option (List Op) :=
  let wire := bundleMOV_PR_ROT_IMM low high ip index
  if wire.getLsbD 394 then some (cI24Slot (NativePredicateRotate.projected wire) flags
    (cStop (templateBits low) index)) else none

noncomputable def sdmI24BundleIR (low high ip : Word) (index : BitVec 2) (flags : Flags) :
    Option (List Op) := by
  classical
  exact if NativePredicateRotate.sdmEncoding low high index then
    some (i24SlotIR (NativePredicateRotate.sdmRecord (slotBits low high index) ip index)
      flags (IA64Add.templateAddStop (templateBits low) index))
  else none

theorem i24BundleEmission (low high ip : Word) (index : BitVec 2) (flags : Flags) :
    cI24BundleIR low high ip index flags = sdmI24BundleIR low high ip index flags := by
  have selected := (MOV_PR_ROT_IMM_complete low high ip index).2
  have encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.iMisc .rotatingPredicates) low high index ↔ NativePredicateRotate.sdmEncoding low high index :=
    Iff.rfl
  rw [encoding] at selected
  by_cases legal : NativePredicateRotate.sdmEncoding low high index
  · have accepted := selected.mpr legal
    simp only [cI24BundleIR, sdmI24BundleIR, if_pos accepted, if_pos legal,
      NativePredicateRotate.decodedRecord_matches _ _ _ _ legal,
      IA64Add.emittedStop_matches _ _ legal.1, i24Slot_matches]
  · have rejected : ¬ (bundleMOV_PR_ROT_IMM low high ip index).getLsbD 394 = true :=
      fun valid => legal (selected.mp valid)
    simp only [cI24BundleIR, sdmI24BundleIR, if_neg rejected, if_neg legal]

-- The linear stream assigns a unique symbolic name to each shared
-- conditional branch target. Offsets, constants and temporaries retain the
-- width and role they have in the TCG API, before optimization.
inductive LinearOp where
  | write64 (dst : IA64Slot.Register) (src : IA64Slot.Expr)
  | storeGroup8 (group : Bool)
  | loadSuppression64 (dst : Label)
  | computeGuard64 (dst : Label) (expr : IA64Slot.Expr)
  | saveSuppression64 (mask : Word)
  | brcondEqZero64 (src : Label) (target : Label)
  | brcondPrEqZero64 (src : Fin 64) (target : Label)
  | setLabel (label : Label)
  | call (helper : Call)
  | storeFaultSlot32 (ri : BitVec 32)
  | exitTbNullZero | lookupAndGotoPtr

def linearEffect (atOp : Nat) (path : List Bool) : Effect → List LinearOp
  | .nop => []
  | .write .group (.literal value) => [.storeGroup8 (value != 0)]
  | .write dst source => [.write64 dst source]
  | .ifNonzero test yes =>
    let label := Label.controlEnd atOp path
    let guard := match test with
      | .input .savedSuppression => LinearOp.loadSuppression64 label
      | _ => LinearOp.computeGuard64 label test
    [guard, .brcondEqZero64 label label] ++ linearEffect atOp (true :: path) yes ++ [.setLabel label]
  | .sequence a b => linearEffect atOp (false :: path) a ++ linearEffect atOp (true :: path) b
  | .debug request => [.call (.instructionDebug request.bundle (request.slot.setWidth 32))]
  | .clearSuppression => [.call .clearPsrFaultSuppression]
  | .native request =>
    [.call (.checkNativeTraps request.target.bundle request.source.bundle
      (request.packedSlots.setWidth 32) (request.conditions.setWidth 32) request.syndrome .cpuPsr)]

def linearOne (suppressionMask : Word) (index : Nat) : Op → List LinearOp
  | .control effect => linearEffect index [] effect
  | .storeSuppressionMaskFromPsr => [.saveSuppression64 suppressionMask]
  | .branchPrEqZero qp target => [.brcondPrEqZero64 qp target]
  | .bind label => [.setLabel label]
  | .call helper => [.call helper]
  | .storeFaultSlot ri => [.storeFaultSlot32 ri]
  | .exitTbNullZero => [.exitTbNullZero]
  | .lookupAndGotoPtr => [.lookupAndGotoPtr]

def linear (suppressionMask : Word) (ops : List Op) : List LinearOp :=
  ops.zipIdx.flatMap fun (op, index) => linearOne suppressionMask index op

theorem i24LinearEmission (low high ip : Word) (index : BitVec 2) (flags : Flags) :
    (cI24BundleIR low high ip index flags).map (linear cI24SuppressionMask) =
      (sdmI24BundleIR low high ip index flags).map (linear 0x28e000000000) := by
  rw [i24BundleEmission]
  rfl

end NativeRegisterEmission

namespace NativeRegisterEmission

open FullDecodeSpec
open IA64HelperEmitters (Host Metadata TempPointer)

inductive BodyIR where
  | brcondEqZeroI64 (source : Fin 64) (target : Label)
  | setLabel (target : Label)
  | call (outputs inputs : Nat) (args : List TempPointer)
      (function metadataRecord : String) (info : Metadata)

-- The ABI for this one helper has zero outputs and three contiguous,
-- unextended operands. callN adds the function and metadata after the
-- three temporaries and publishes INDEX_op_call in the selected insertion
-- position. The list app includes an arbitrary following stream.
def cWritePrIR (c : IA64HelperEmitters.Call) (after : List BodyIR) : List BodyIR :=
  .call 0 c.arity c.inputs c.metadata.function c.passMetadataAddress c.metadata :: after

def pushGenericBody (host : Host) (base env : Word) (constant : Word → Word) (after : List BodyIR) :
    List Op → List BodyIR
  | [] => after
  | op :: rest =>
    let tail := pushGenericBody host base env constant after rest
    match op with
    | .branchPrEqZero qp target => .brcondEqZeroI64 qp target :: tail
    | .bind target => .setLabel target :: tail
    | .call (.writePr value mask) =>
      let handles := fun n => if n = 0 then env else if n = 1 then constant value else constant mask
      IA64HelperEmitters.emit (IA64HelperEmitters.compiled_write_pr host) base handles cWritePrIR tail
    | _ => tail

def writePrCallIR (base env value mask : Word) : BodyIR :=
  .call 0 3 [⟨base + env, .ptr⟩, ⟨base + value, .i64⟩, ⟨base + mask, .i64⟩]
    "helper_write_pr" "helper_info_write_pr"
    ⟨"helper_info_write_pr", "helper_write_pr", "void (CPUArchState *, uint64_t, uint64_t)",
      "write_pr", 2352, 0⟩

def specGenericBody (qp : Fin 64) (fact : Option Bool) (call : BodyIR)
    (after : List BodyIR) : List BodyIR :=
  match fact with
  | some false => after
  | some true => call :: after
  | none => if qp = 0 then call :: after else
    .brcondEqZeroI64 qp .predicateEnd :: call :: .setLabel .predicateEnd :: after

theorem i24GenericBodyEmission (i : IA64Tcg.Slot) (zero one : Word)
    (host : Host) (base env : Word) (constant : Word → Word) (after : List BodyIR) :
    pushGenericBody host base env constant after (cI24Body i zero one) =
      specGenericBody i.qp (specFact zero one i.qp)
        (writePrCallIR base env (constant i.imm) (constant 0xffffffffffff0000)) after := by
  rw [i24Body_matches]
  cases specFact zero one i.qp with
  | none =>
    by_cases p0 : i.qp = 0 <;>
      simp only [i24Body, specGenericBody, p0, if_true, if_false, pushGenericBody,
        IA64HelperEmitters.gen_helper_write_pr] <;> rfl
  | some fact =>
    cases fact <;>
      simp only [i24Body, specGenericBody, pushGenericBody, IA64HelperEmitters.gen_helper_write_pr] <;> rfl

def cI24GenericBundleBody (low high ip : Word) (index : BitVec 2) (flags : Flags)
    (host : Host) (base env : Word) (constant : Word → Word) (after : List BodyIR) :
    Option (List BodyIR) :=
  let wire := FullDecodeImplementation.bundleMOV_PR_ROT_IMM low high ip index
  if wire.getLsbD 394 then some
    (pushGenericBody host base env constant after
      (cI24Body (NativePredicateRotate.projected wire) flags.zero flags.one))
  else none

noncomputable def specI24GenericBundleBody (low high ip : Word) (index : BitVec 2)
    (flags : Flags) (base env : Word) (constant : Word → Word) (after : List BodyIR) :
    Option (List BodyIR) := by
  classical
  exact if NativePredicateRotate.sdmEncoding low high index then
    let i := NativePredicateRotate.sdmRecord (FullDecodeSpec.slotBits low high index) ip index
    some (specGenericBody i.qp (specFact flags.zero flags.one i.qp)
      (writePrCallIR base env (constant i.imm) (constant 0xffffffffffff0000)) after)
  else none

theorem i24GenericBundleBody (low high ip : Word) (index : BitVec 2) (flags : Flags)
    (host : Host) (base env : Word) (constant : Word → Word) (after : List BodyIR) :
    cI24GenericBundleBody low high ip index flags host base env constant after =
      specI24GenericBundleBody low high ip index flags base env constant after := by
  have selected := (FullDecodeImplementation.MOV_PR_ROT_IMM_complete low high ip index).2
  change BitVec.getLsbD _ 394 = true ↔ NativePredicateRotate.sdmEncoding low high index at selected
  by_cases legal : NativePredicateRotate.sdmEncoding low high index
  · have accepted := selected.mpr legal
    simp only [cI24GenericBundleBody, specI24GenericBundleBody, if_pos accepted, if_pos legal,
      NativePredicateRotate.decodedRecord_matches _ _ _ _ legal, i24GenericBodyEmission]
  · have rejected : ¬ (FullDecodeImplementation.bundleMOV_PR_ROT_IMM low high ip index).getLsbD 394 = true :=
      fun valid => legal (selected.mp valid)
    simp only [cI24GenericBundleBody, specI24GenericBundleBody, if_neg rejected, if_neg legal]

theorem i24EmissionWithGenericBody :
    (∀ (low high ip : Word) (index : BitVec 2) (flags : Flags),
      (cI24BundleIR low high ip index flags).map (linear cI24SuppressionMask) =
        (sdmI24BundleIR low high ip index flags).map (linear 0x28e000000000)) ∧
    (∀ (low high ip : Word) (index : BitVec 2) (flags : Flags)
      (host : Host) (base env : Word) (constant : Word → Word) (after : List BodyIR),
      cI24GenericBundleBody low high ip index flags host base env constant after =
        specI24GenericBundleBody low high ip index flags base env constant after) :=
  ⟨i24LinearEmission, i24GenericBundleBody⟩

end NativeRegisterEmission

namespace NativeRegisterEmission

open FullDecodeSpec
open IA64GenericTail (Abi Operation ExitOptions)

abbrev GenericIR := IA64GenericBookkeeping.GenericIR Label
open IA64GenericBookkeeping (moveIR andIR orIR xorIR plainAndMask)

-- These checked guards ensure no selected I24 operation reaches the
-- extract or NOT legalization branches of the generic API.
def checkedAnd
    (dst src : IA64GenericBookkeeping.TcgValue Label) (mask : Word) : Option (List GenericIR) :=
  if mask == 0 || mask == -1 || mask &&& (mask + 1) != 0 then
    some (andIR dst src mask) else none

def checkedXor
    (dst src : IA64GenericBookkeeping.TcgValue Label) (mask : Word) : Option (List GenericIR) :=
  if mask == -1 then none else some (xorIR dst src mask)

def primitiveIR (site : Nat) : LinearOp → Option (List GenericIR)
  | .write64 .psr (.band (.input .psr) (.literal mask)) => checkedAnd .psr .psr mask
  | .write64 .psr (.bor (.input .psr) (.literal mask)) => some (orIR .psr .psr mask)
  | .write64 .psr (.bxor (.input .psr) (.literal mask)) => checkedXor .psr .psr mask
  | .write64 .ip (.literal target) => some (moveIR .ip (.literal target))
  | .write64 .history (.literal source) => some [.stI64 (.literal source) .iipa]
  | .write64 .savedPsr (.input .psr) => some [.stI64 .psr .savedPsr]
  | .storeGroup8 group => some [.st8I32 (if group then 1 else 0) .groupStart]
  | .loadSuppression64 label => some [.ldI64 (.guard label) .savedSuppression]
  | .computeGuard64 label (.band (.input .psr) (.literal mask)) => checkedAnd (.guard label) .psr mask
  | .saveSuppression64 mask => do
    let before ← checkedAnd (.suppression site) .psr mask
    pure (before ++ [.stI64 (.suppression site) .savedSuppression])
  | .brcondEqZero64 src target => some [.brcondI64 false (.guard src) 0 target]
  | .brcondPrEqZero64 src target => some [.brcondI64 false (.pr src) 0 target]
  | .setLabel label => some [.setLabel label]
  | .storeFaultSlot32 ri => some [.stI32 ri .faultSlot]
  | _ => none

def tailHelper : Call → IA64GenericTail.Helper
  | .writePr immediate mask => .writePr immediate mask
  | .instructionDebug ip slot => .debug ip slot
  | .clearPsrFaultSuppression => .clearSuppression
  | .checkNativeTraps target source packed conditions isr .cpuPsr =>
    .native target source packed conditions isr

structure GenericOptions where
  abi : Abi
  noGotoPtr : Bool
  pluginConfigured : Bool
  pluginInsn : Bool

def GenericOptions.exit (o : GenericOptions) (irq : Bool) : ExitOptions :=
  ⟨irq, o.noGotoPtr, o.pluginConfigured, o.pluginInsn⟩

def cLower (host : IA64HelperEmitters.Host) (o : GenericOptions) (site : Nat) (op : LinearOp) :
    Option (List GenericIR) :=
  match op with
  | .call c => some ((IA64GenericTail.cEmitHelper host o.abi site (tailHelper c)).map .generic)
  | .exitTbNullZero => some ((IA64GenericTail.cExit host o.abi site (o.exit true)).map .generic)
  | .lookupAndGotoPtr => some ((IA64GenericTail.cExit host o.abi site (o.exit false)).map .generic)
  | _ => primitiveIR site op

def lower (o : GenericOptions) (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call c => some ((IA64GenericTail.emitHelper o.abi site (tailHelper c)).map .generic)
  | .exitTbNullZero => some [.generic (.exitTb 0)]
  | .lookupAndGotoPtr => some ((IA64GenericTail.exit o.abi site (o.exit false)).map .generic)
  | _ => primitiveIR site op

theorem lower_matches (host : IA64HelperEmitters.Host) (o : GenericOptions) (site : Nat)
    (op : LinearOp) : cLower host o site op = lower o site op := by
  cases op <;> simp [cLower, lower, IA64GenericTail.helperPublication, IA64GenericTail.exitPublication,
    IA64GenericTail.exit, GenericOptions.exit]

def publish (step : Nat → LinearOp → Option (List GenericIR))
    (site : Nat) : List LinearOp → Option (List GenericIR)
  | [] => some []
  | op :: rest => do
    let first ← step site op
    let following ← publish step (site + 1) rest
    pure (first ++ following)

theorem genericI24Emission (low high ip : Word) (index : BitVec 2) (flags : Flags)
    (host : IA64HelperEmitters.Host) (options : GenericOptions) :
    ((cI24BundleIR low high ip index flags).map (linear cI24SuppressionMask)).bind
      (publish (cLower host options) 0) =
    ((sdmI24BundleIR low high ip index flags).map (linear 0x28e000000000)).bind
      (publish (lower options) 0) := by
  rw [i24LinearEmission]
  have pointwise : cLower host options = lower options := by
    funext site op
    exact lower_matches host options site op
  rw [pointwise]

end NativeRegisterEmission

namespace NativeRegisterEmission

open IA64Slot (Effect Slot)
open FullDecodeSpec
set_option linter.unusedVariables false

def Supported (op : LinearOp) : Prop :=
  ∀ options site, (lower options site op).isSome = true

def SupportedEffect (e : Effect) : Prop :=
  ∀ index path op, op ∈ linearEffect index path e → Supported op

private theorem knownSupported (known : Option Word) (slot : Word) :
    SupportedEffect (IA64Slot.emitRI known slot) := by
  intro index path op mem options site
  cases known with
  | none =>
    simp only [IA64Slot.emitRI] at mem
    by_cases first : slot = 0#64
    · rw [if_pos first] at mem
      simp [linearEffect] at mem
      subst op
      rfl
    · rw [if_neg first] at mem
      simp [linearEffect] at mem
      rcases mem with rfl | rfl <;> rfl
  | some known =>
    by_cases same : known = slot <;> simp [IA64Slot.emitRI, same, linearEffect] at mem
    subst op
    have noNot : ((known ^^^ slot) <<< 41#64) ≠ (-1 : BitVec 64) := by
      bv_decide
    change (checkedXor .psr .psr ((known ^^^ slot) <<< 41#64)).isSome = true
    simp only [checkedXor, beq_iff_eq, if_neg noNot, Option.isSome_some]

private theorem advanceSupported (known : Option Word) (ip : Word) (slot : IA64Slot.Slot) :
    SupportedEffect (IA64Slot.emitAdvance known ip slot false) := by
  intro index path op mem
  cases slot with
  | first => exact knownSupported known 1 index path op mem
  | second => exact knownSupported known 2 index path op mem
  | third =>
    change op ∈ linearEffect index (false :: path) (IA64Slot.emitRI known 0) ++
      [LinearOp.write64 .ip (.literal (ip + 16))] at mem
    simp only [List.mem_append, List.mem_singleton] at mem
    rcases mem with ri | rfl
    · exact knownSupported known 0 _ _ _ ri
    · intro options site
      rfl

private theorem debugSupported (dynamic db : Bool) (address : IA64Slot.Address) :
    SupportedEffect (IA64Slot.emitDebug dynamic db address) := by
  intro index path op mem options site
  cases dynamic <;> cases db <;> simp [IA64Slot.emitDebug, linearEffect] at mem
  all_goals rcases mem with rfl | rfl | rfl | rfl <;> rfl

private theorem successSupported (known : Option Bool) (record track : Bool) (ip : Word) :
    SupportedEffect (IA64Slot.emitSuccess known record track ip) := by
  intro index path op mem options site
  rcases known with _ | ⟨_|_⟩ <;> cases record <;> cases track <;>
    simp [IA64Slot.emitSuccess, linearEffect] at mem
  all_goals
    repeat' first
      | solve | subst op; rfl
      | rcases mem with rfl | mem
    all_goals rfl

private theorem groupSupported (stop : Bool) :
    SupportedEffect (IA64Slot.emitGroupAtExit stop) := by
  intro index path op mem options site
  simp [IA64Slot.emitGroupAtExit, linearEffect] at mem
  subst op
  rfl

private theorem lowerTotal (options : GenericOptions) (site : Nat) (ops : List LinearOp)
    (support : ∀ op ∈ ops, Supported op) : (publish (lower options) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have head := support hd List.mem_cons_self options site
    have tail := ih (site + 1) (fun op mem => support op (List.mem_cons_of_mem _ mem))
    cases h : lower options site hd <;> cases t : publish (lower options) (site + 1) tl <;>
      simp_all [publish]

def SupportedOps (ops : List Op) : Prop :=
  ∀ op ∈ ops, ∀ atOp raw, raw ∈ linearOne 0x28e000000000 atOp op → Supported raw

private theorem supportedAppend {a b : List Op} :
    SupportedOps (a ++ b) ↔ SupportedOps a ∧ SupportedOps b := by
  simp [SupportedOps, or_imp, forall_and]

private theorem supportedControl (e : Effect) (ok : SupportedEffect e) :
    SupportedOps [.control e] := by
  intro op mem atOp raw selected
  simp only [List.mem_singleton] at mem
  subst op
  exact ok atOp [] raw selected

private theorem supportedBody (qp : Fin 64) (imm : Word) (fact : Option Bool) :
    SupportedOps (i24Body qp imm fact) := by
  intro op mem atOp raw selected options site
  cases fact with
  | none =>
    by_cases p0 : qp = 0 <;> simp [i24Body, p0] at mem
    · subst op
      simp [linearOne] at selected
      subst raw
      rfl
    · rcases mem with rfl | rfl | rfl <;>
        simp [linearOne] at selected <;> subst raw <;> rfl
  | some value =>
    cases value <;> simp [i24Body] at mem
    subst op
    simp [linearOne] at selected
    subst raw
    rfl

theorem supportedSlot (i : IA64Tcg.Slot) (flags : Flags) (stop : Bool) :
    SupportedOps (i24SlotIR i flags stop) := by
  let c := flags.context
  let slot := IA64Add.realSlot i.ri
  have pre : SupportedOps [.control (IA64Slot.emitRI c.knownRI slot.number),
      .control (IA64Slot.emitDebug c.debugDynamic c.debugFlag ⟨i.ip, slot.number⟩)] := by
    intro op mem atOp raw selected
    simp [List.mem_cons] at mem
    rcases mem with rfl | rfl
    · exact knownSupported c.knownRI slot.number atOp [] raw selected
    · exact debugSupported c.debugDynamic c.debugFlag _ atOp [] raw selected
  have capture : SupportedOps
      (if c.trackSuppression then [.storeSuppressionMaskFromPsr] else []) := by
    intro op mem atOp raw selected options site
    split at mem <;> simp_all [linearOne] <;> rfl
  have complete : SupportedOps
      (if c.trapDynamic || c.singleStepFlag ||
          !(if c.virtualAddress then c.vaImplemented else c.paImplemented) then
        [.call (.checkNativeTraps (IA64Slot.SDM.successor i.ip slot false).bundle i.ip
          ((4 * slot.number + (IA64Slot.SDM.successor i.ip slot false).slot).setWidth 32) 0 0 .cpuPsr)]
      else []) := by
    intro op mem atOp raw selected options site
    split at mem <;> simp_all [linearOne] <;> rfl
  have footer : SupportedOps (if c.trackSuppression then [.control (IA64Slot.emitGroupAtExit stop),
      .storeFaultSlot ((IA64Slot.SDM.successor i.ip slot false).slot.setWidth 32),
      if flags.irqDefer then .exitTbNullZero else .lookupAndGotoPtr] else []) := by
    intro op mem atOp raw selected options site
    split at mem <;> simp [List.mem_cons] at mem
    · rcases mem with rfl | rfl | rfl
      · exact groupSupported stop atOp [] raw selected options site
      · simp [linearOne] at selected
        subst raw
        rfl
      · cases defer : flags.irqDefer <;> simp [defer, linearOne] at selected <;> subst raw <;> rfl
  simp only [i24SlotIR, supportedAppend]
  exact ⟨⟨⟨⟨⟨⟨pre, capture⟩, supportedBody _ _ _⟩,
    supportedControl _ (successSupported _ _ _ _)⟩, complete⟩,
    supportedControl _ (advanceSupported _ _ _)⟩, footer⟩

theorem i24GenericCodeExists (low high ip : Word) (index : BitVec 2) (flags : Flags)
    (options : GenericOptions) (enc : NativePredicateRotate.sdmEncoding low high index) :
    (((sdmI24BundleIR low high ip index flags).map (linear 0x28e000000000)).bind
      (publish (lower options) 0)).isSome = true := by
  simp only [sdmI24BundleIR, if_pos enc, Option.map_some, Option.bind_some]
  apply lowerTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  exact supportedSlot _ _ _ op (List.fst_mem_of_mem_zipIdx item) atOp raw selected

theorem i24SlotGenericPublication (low high ip : Word) (index : BitVec 2) (flags : Flags)
    (host : IA64HelperEmitters.Host) (options : GenericOptions) :
    let actual := ((cI24BundleIR low high ip index flags).map (linear cI24SuppressionMask)).bind
      (publish (cLower host options) 0)
    let expected := ((sdmI24BundleIR low high ip index flags).map (linear 0x28e000000000)).bind
      (publish (lower options) 0)
    actual = expected ∧ (NativePredicateRotate.sdmEncoding low high index → actual.isSome = true) := by
  refine ⟨genericI24Emission low high ip index flags host options, ?_⟩
  intro enc
  rw [genericI24Emission]
  exact i24GenericCodeExists low high ip index flags options enc

end NativeRegisterEmission
