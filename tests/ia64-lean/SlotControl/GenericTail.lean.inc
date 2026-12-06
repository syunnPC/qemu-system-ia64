/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64GenericTail

open IA64HelperEmitters (Host TempKind Metadata Wrapper)

abbrev Word := BitVec 64

inductive Ref where
  | env | cpuPsr | cpuIp
  | i32 (value : BitVec 32)
  | i64 (value : Word)
  | extended (site ordinal : Nat)
  | lookupResult (site : Nat)
  | simdResult (site : Nat)
  | systemRead (site : Nat) | systemIndex32 (site : Nat)
  | packedPr (site : Nat)
  | regionRead (site : Nat)
  | gr (index : Fin 128)
  | memoryAddress (site : Nat)
  | atomicOperand (index : Nat)
  | branchTarget (site : Nat) | savedTrapPsr (site : Nat)
  | branchDecision (site : Nat) | fillResult (site : Nat)
  deriving DecidableEq

structure Operand where
  kind : TempKind
  ref : Ref
  deriving DecidableEq

inductive Operation where
  | extuI32I64 (dst src : Ref)
  | call (outputs inputs : List Operand) (meta : Metadata)
  | pluginCb (reason : Nat)
  | gotoPtr (pointer64 : Bool) (target : Ref)
  | gotoTb (slot : Fin 2)
  | exitTb (argument : Word)
  deriving DecidableEq

-- The generic builder distinguishes the call input array from the ABI
-- register/stack slots. "Even" advances only the ABI slot counter.
inductive I32Layout where
  | normal | even | extendUnsigned
  deriving DecidableEq

structure Abi where
  pointer64 : Bool
  i32Layout : I32Layout
  evenI64 : Bool
  deriving DecidableEq

def usesI32 (abi : Abi) (kind : TempKind) : Bool :=
  kind == .i32 || (kind == .ptr && !abi.pointer64)

def needsExtension (abi : Abi) (kind : TempKind) : Bool :=
  usesI32 abi kind && abi.i32Layout == .extendUnsigned

def needsEven (abi : Abi) (kind : TempKind) : Bool :=
  if usesI32 abi kind then abi.i32Layout == .even else abi.evenI64

structure Location where
  index : Nat
  argumentSlot : Nat
  extendUnsigned : Bool
  deriving DecidableEq

def cLayout (abi : Abi) (index slot : Nat) : List Operand → List Location
  | [] => []
  | arg :: rest =>
    let here := if needsEven abi arg.kind then slot + slot % 2 else slot
    ⟨index, here, needsExtension abi arg.kind⟩ :: cLayout abi (index + 1) (here + 1) rest

def cAppendCall (abi : Abi) (site : Nat) (out args : List Operand) (meta : Metadata) :
    List Operation :=
  let locations := cLayout abi 0 0 args
  let cells := locations.zip args
  let ext := cells.filterMap fun (loc, arg) =>
    if loc.extendUnsigned then some (.extuI32I64 (.extended site loc.index) arg.ref) else none
  let passed := cells.map fun (loc, arg) =>
    if loc.extendUnsigned then ⟨.i64, .extended site loc.index⟩ else arg
  ext ++ [.call out passed meta]

private theorem layoutPositions (abi : Abi) (index slot : Nat) (args : List Operand) :
    ((cLayout abi index slot args).zip args).map
       (fun (loc, arg) => (loc.index, loc.extendUnsigned, arg)) =
      (args.zipIdx index).map (fun (arg, ordinal) => (ordinal, needsExtension abi arg.kind, arg)) := by
  induction args generalizing index slot with
  | nil => rfl
  | cons arg rest ih => simp [cLayout, List.zipIdx_cons, ih]

def appendCall (abi : Abi) (site : Nat) (out args : List Operand) (meta : Metadata) :
    List Operation :=
  let typed := args.zipIdx
  (typed.filterMap fun (arg, index) =>
    if needsExtension abi arg.kind then some (.extuI32I64 (.extended site index) arg.ref) else none) ++
  [.call out (typed.map fun (arg, index) =>
    if needsExtension abi arg.kind then ⟨.i64, .extended site index⟩ else arg) meta]

-- Only unsigned 32-bit or native pointer operands are involved in these
-- helpers. The indices into the actual TCG operation are independent of
-- even-slot padding in the host ABI layout.
theorem callPublication (abi : Abi) (site : Nat) (out args : List Operand) (meta : Metadata) :
    cAppendCall abi site out args meta = appendCall abi site out args meta := by
  have layout := layoutPositions abi 0 0 args
  have extensions := congrArg (List.filterMap fun (index, extend, arg) =>
    if extend then some (Operation.extuI32I64 (.extended site index) arg.ref) else none) layout
  have passed := congrArg (List.map fun (index, extend, arg) =>
    if extend then (⟨.i64, .extended site index⟩ : Operand) else arg) layout
  simp only [List.filterMap_map, List.map_map, Function.comp_def] at extensions passed
  simp only [cAppendCall, appendCall]
  rw [extensions, passed]

inductive Helper where
  | writePr (value mask : Word)
  | writePrGr (value : Ref) (mask : Word)
  | readPr
  | readRegion (index : Ref)
  | raiseException (code : BitVec 32) (ip raw : Word) (slot : BitVec 32)
  | raiseNaT (access ipAndSlot : Word)
  | debug (ip : Word) (slot : BitVec 32)
  | clearSuppression
  | native (target source : Word) (slots conditions : BitVec 32) (baseIsr : Word)
  | tlbSerialize (includeData includeInstruction : BitVec 32)
  | lookup
  deriving DecidableEq

def cWrapper (host : Host) : Helper → Wrapper
  | .writePr .. | .writePrGr .. => IA64HelperEmitters.compiled_write_pr host
  | .readPr => IA64HelperEmitters.compiled_read_pr host
  | .readRegion .. => IA64HelperEmitters.compiled_mov_rrgr_read host
  | .raiseException .. => IA64HelperEmitters.compiled_raise_exception host
  | .raiseNaT .. => IA64HelperEmitters.compiled_raise_nat_consumption host
  | .debug .. => IA64HelperEmitters.compiled_instruction_debug host
  | .clearSuppression => IA64HelperEmitters.compiled_clear_psr_fault_suppression host
  | .native .. => IA64HelperEmitters.compiled_check_native_traps host
  | .tlbSerialize .. => IA64HelperEmitters.compiled_tlb_serialize host
  | .lookup => IA64HelperEmitters.compiled_lookup_tb_ptr host

def cHandles (site : Nat) : Helper → List Ref
  | .writePr val mask => [.env, .i64 val, .i64 mask]
  | .writePrGr val mask => [.env, val, .i64 mask]
  | .readPr => [.packedPr site, .env]
  | .readRegion index => [.regionRead site, .env, index]
  | .raiseException code ip raw slot => [.env, .i32 code, .i64 ip, .i64 raw, .i32 slot]
  | .raiseNaT access ipAndSlot => [.env, .i64 access, .i64 ipAndSlot]
  | .debug ip slot => [.env, .i64 ip, .i32 slot]
  | .clearSuppression => [.env]
  | .native target source slots conditions baseIsr =>
    [.env, .i64 target, .i64 source, .i32 slots, .i32 conditions, .i64 baseIsr, .cpuPsr]
  | .tlbSerialize includeData includeInstruction => [.env, .i32 includeData, .i32 includeInstruction]
  | .lookup => [.lookupResult site, .env]

def cEmitHelper (host : Host) (abi : Abi) (site : Nat) (h : Helper) : List Operation :=
  let wrapper := cWrapper host h
  let source := cHandles site h
  let operand := fun ref : IA64HelperEmitters.Operand =>
    Operand.mk ref.conversion (source[ref.parameter]?.getD .env)
  let out := (wrapper.result.map operand).toList
  cAppendCall abi site out (wrapper.inputs.map operand) wrapper.metadata

def debugMetadata : Metadata :=
  ⟨"helper_info_instruction_debug", "helper_instruction_debug",
    "void (CPUArchState *, uint64_t, uint32_t)", "instruction_debug", 1328, 2⟩

def nativeMetadata : Metadata :=
  ⟨"helper_info_check_native_traps", "helper_check_native_traps",
    "void (CPUArchState *, uint64_t, uint64_t, uint32_t, uint32_t, uint64_t, uint64_t)",
    "check_native_traps", 9513264, 2⟩

def clearMetadata : Metadata :=
  ⟨"helper_info_clear_psr_fault_suppression", "helper_clear_psr_fault_suppression",
    "void (CPUArchState *)", "clear_psr_fault_suppression", 48, 0⟩

def serializeMetadata : Metadata :=
  ⟨"helper_info_tlb_serialize", "helper_tlb_serialize",
    "void (CPUArchState *, uint32_t, uint32_t)", "tlb_serialize", 1200, 0⟩

def lookupMetadata : Metadata :=
  ⟨"helper_info_lookup_tb_ptr", "helper_lookup_tb_ptr",
    "const void *(CPUArchState *)", "lookup_tb_ptr", 54, 6⟩

def writePrMetadata : Metadata :=
  ⟨"helper_info_write_pr", "helper_write_pr", "void (CPUArchState *, uint64_t, uint64_t)",
    "write_pr", 2352, 0⟩

def readPrMetadata : Metadata :=
  ⟨"helper_info_read_pr", "helper_read_pr", "uint64_t (CPUArchState *)", "read_pr", 52, 6⟩

def regionReadMetadata : Metadata :=
  ⟨"helper_info_mov_rrgr_read", "helper_mov_rrgr_read",
    "uint64_t (CPUArchState *, uint64_t)", "mov_rrgr_read", 308, 5⟩

def raiseMetadata : Metadata :=
  ⟨"helper_info_raise_exception", "helper_raise_exception",
    "void (CPUArchState *, uint32_t, uint64_t, uint64_t, uint32_t) __attribute__((noreturn))",
    "raise_exception", 84144, 8⟩

def natMetadata : Metadata :=
  ⟨"helper_info_raise_nat_consumption", "helper_raise_nat_consumption",
    "void (CPUArchState *, uint64_t, uint64_t) __attribute__((noreturn))",
    "raise_nat_consumption", 2352, 8⟩

def emitHelper (abi : Abi) (site : Nat) : Helper → List Operation
  | .writePr val mask =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, .i64 val⟩, ⟨.i64, .i64 mask⟩] writePrMetadata
  | .writePrGr val mask =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, val⟩, ⟨.i64, .i64 mask⟩] writePrMetadata
  | .readPr => appendCall abi site [⟨.i64, .packedPr site⟩] [⟨.ptr, .env⟩] readPrMetadata
  | .readRegion index => appendCall abi site [⟨.i64, .regionRead site⟩]
      [⟨.ptr, .env⟩, ⟨.i64, index⟩] regionReadMetadata
  | .raiseException code ip raw slot =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i32, .i32 code⟩, ⟨.i64, .i64 ip⟩,
      ⟨.i64, .i64 raw⟩, ⟨.i32, .i32 slot⟩] raiseMetadata
  | .raiseNaT access ipAndSlot =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, .i64 access⟩, ⟨.i64, .i64 ipAndSlot⟩] natMetadata
  | .debug ip slot =>
    appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, .i64 ip⟩, ⟨.i32, .i32 slot⟩] debugMetadata
  | .clearSuppression => appendCall abi site [] [⟨.ptr, .env⟩] clearMetadata
  | .native target source slots conditions baseIsr =>
    appendCall abi site []
      [⟨.ptr, .env⟩, ⟨.i64, .i64 target⟩, ⟨.i64, .i64 source⟩, ⟨.i32, .i32 slots⟩,
       ⟨.i32, .i32 conditions⟩, ⟨.i64, .i64 baseIsr⟩, ⟨.i64, .cpuPsr⟩] nativeMetadata
  | .tlbSerialize includeData includeInstruction => appendCall abi site []
    [⟨.ptr, .env⟩, ⟨.i32, .i32 includeData⟩, ⟨.i32, .i32 includeInstruction⟩] serializeMetadata
  | .lookup => appendCall abi site [⟨.ptr, .lookupResult site⟩] [⟨.ptr, .env⟩] lookupMetadata

theorem helperPublication (host : Host) (abi : Abi) (site : Nat) (h : Helper) :
    cEmitHelper host abi site h = emitHelper abi site h := by
  cases host <;> cases h <;> simp only [cEmitHelper, callPublication] <;> rfl

def cEmitNativeRefs (host : Host) (abi : Abi) (site : Nat) (target psr : Ref)
    (source : Word) (slots conditions : BitVec 32) (baseIsr : Word) : List Operation :=
  let wrapper := IA64HelperEmitters.compiled_check_native_traps host
  let handles := [Ref.env, target, .i64 source, .i32 slots, .i32 conditions, .i64 baseIsr, psr]
  let operand := fun ref : IA64HelperEmitters.Operand =>
    Operand.mk ref.conversion (handles[ref.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map operand).toList (wrapper.inputs.map operand) wrapper.metadata

def emitNativeRefs (abi : Abi) (site : Nat) (target psr : Ref)
    (source : Word) (slots conditions : BitVec 32) (baseIsr : Word) : List Operation :=
  appendCall abi site []
    [⟨.ptr, .env⟩, ⟨.i64, target⟩, ⟨.i64, .i64 source⟩, ⟨.i32, .i32 slots⟩,
     ⟨.i32, .i32 conditions⟩, ⟨.i64, .i64 baseIsr⟩, ⟨.i64, psr⟩] nativeMetadata

theorem nativeRefsPublication (host : Host) (abi : Abi) (site : Nat) (target psr : Ref)
    (source : Word) (slots conditions : BitVec 32) (baseIsr : Word) :
    cEmitNativeRefs host abi site target psr source slots conditions baseIsr =
      emitNativeRefs abi site target psr source slots conditions baseIsr := by
  cases host <;> simp only [cEmitNativeRefs, callPublication] <;> rfl

structure ExitOptions where
  irqDeferred : Bool
  noGotoPtr : Bool
  pluginConfigured : Bool
  pluginInsn : Bool
  deriving DecidableEq

def cExit0 : List Operation := [.exitTb 0]

def cLookup (host : Host) (abi : Abi) (site : Nat) (o : ExitOptions) : List Operation :=
  if o.noGotoPtr then cExit0
  else (if o.pluginConfigured then
      if o.pluginInsn then [.pluginCb @PLUGIN_AFTER_TB@] else [] else []) ++
    cEmitHelper host abi site .lookup ++ [.gotoPtr abi.pointer64 (.lookupResult site)]

def cExit (host : Host) (abi : Abi) (site : Nat) (o : ExitOptions) : List Operation :=
  if o.irqDeferred then cExit0 else cLookup host abi site o

-- The fallback exit never publishes the plugin marker or calls lookup.
def exit (abi : Abi) (site : Nat) (o : ExitOptions) : List Operation :=
  if o.irqDeferred || o.noGotoPtr then [.exitTb 0]
  else (if o.pluginConfigured && o.pluginInsn then [.pluginCb 3] else []) ++
    emitHelper abi site .lookup ++ [.gotoPtr abi.pointer64 (.lookupResult site)]

theorem exitPublication (host : Host) (abi : Abi) (site : Nat) (o : ExitOptions) :
    cExit host abi site o = exit abi site o := by
  rcases o with ⟨irq, noPtr, configured, insn⟩
  cases irq <;> cases noPtr <;> cases configured <;> cases insn <;>
    simp [cExit, cLookup, cExit0, exit, helperPublication]

-- The C null-preserving split-WX conversion precedes the pointer-width
-- addition of the exit indicator. The frontend supplies a permitted
-- direct-chain slot and an initialized TB address.
def ptrWord (abi : Abi) (value : Word) : Word :=
  if abi.pointer64 then value else (value.setWidth 32).zeroExtend 64

def cDirect (abi : Abi) (o : ExitOptions) (tbRW splitWxDiff : Word) (slot : Fin 2) :
    List Operation :=
  let tb := ptrWord abi tbRW
  let rx := if tb = 0#64 then 0 else ptrWord abi (tb + splitWxDiff)
  let tag := ptrWord abi (rx + BitVec.ofNat 64 slot.val)
  (if o.pluginConfigured then if o.pluginInsn then [.pluginCb @PLUGIN_AFTER_TB@] else [] else []) ++
    [.gotoTb slot, .exitTb tag]

def direct (abi : Abi) (o : ExitOptions) (tbRW splitWxDiff : Word) (slot : Fin 2) :
    List Operation :=
  let tb := ptrWord abi tbRW
  let base := if tb = 0#64 then 0 else tb + splitWxDiff
  (if o.pluginConfigured && o.pluginInsn then [.pluginCb 3] else []) ++
    [.gotoTb slot, .exitTb (ptrWord abi (base + BitVec.ofNat 64 slot.val))]

theorem directPublication (abi : Abi) (o : ExitOptions) (tbRW splitWxDiff : Word) (slot : Fin 2) :
    cDirect abi o tbRW splitWxDiff slot = direct abi o tbRW splitWxDiff slot := by
  have modAdd (value delta : Word) :
      ptrWord abi (ptrWord abi value + delta) = ptrWord abi (value + delta) := by
    cases width : abi.pointer64
    · simp only [ptrWord, width, if_false, Bool.false_eq_true]
      bv_decide
    · simp [ptrWord, width]
  cases cfg : o.pluginConfigured <;> cases live : o.pluginInsn <;>
    by_cases null : ptrWord abi tbRW = 0#64 <;>
    simp only [cDirect, direct, cfg, live, null, if_true, if_false, Bool.false_eq_true,
      Bool.false_and, Bool.true_and, List.nil_append, BitVec.add_assoc, modAdd]

theorem publication :
    (∀ (host : Host) (abi : Abi) (site : Nat) (h : Helper),
      cEmitHelper host abi site h = emitHelper abi site h) ∧
    (∀ (host : Host) (abi : Abi) (site : Nat) (o : ExitOptions),
      cExit host abi site o = exit abi site o) ∧
    (∀ (abi : Abi) (o : ExitOptions) (tbRW splitWxDiff : Word) (slot : Fin 2),
      cDirect abi o tbRW splitWxDiff slot = direct abi o tbRW splitWxDiff slot) :=
  ⟨helperPublication, exitPublication, directPublication⟩

end IA64GenericTail
