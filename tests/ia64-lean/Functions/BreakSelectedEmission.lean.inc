/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace BreakSelectedEmission

open FullDecodeSpec
open NativeRegisterEmission (Flags Label GenericIR LinearOp Op)
open NativeTransferEmission (Options helper cHelper)
open IA64GenericTail (Abi Ref Operand Operation)
open IA64Slot (emitRI emitDebug emitSuccess emitAdvance emitGroupAtExit)

set_option maxHeartbeats 4500000
set_option maxRecDepth 16384

structure SiteOptions where
  firmwareIvt : Bool
  firmwareImage : Bool
  palEntry : Bool
  extract32 : Bool

inductive Request where
  | architecture | fpswa | pal | enter | save | restore
  deriving DecidableEq

def cFirmware (o : SiteOptions) (imm : BitVec 64) : Bool :=
  if imm = 0x100002 then o.firmwareIvt
  else if imm = 0x100003 ∨ imm = 0x100004 then o.firmwareImage else false

def cSelection (o : SiteOptions) (imm : BitVec 64) : Request :=
  if cFirmware o imm then
    if imm = 0x100002 then .enter else if imm = 0x100003 then .save else .restore
  else if imm = 0x100001 then .fpswa
  else if (imm &&& 0x100000#64 != 0#64) && o.palEntry then .pal
  else .architecture

def selection (o : SiteOptions) (imm : BitVec 64) : Request :=
  if decide (imm = 0x100002#64) && o.firmwareIvt then .enter
  else if decide (imm = 0x100003#64) && o.firmwareImage then .save
  else if decide (imm = 0x100004#64) && o.firmwareImage then .restore
  else if imm = 0x100001 then .fpswa
  else if imm.getLsbD 20 && o.palEntry then .pal
  else .architecture

theorem selectionPublication (o : SiteOptions) (imm : BitVec 64) :
    cSelection o imm = selection o imm := by
  have bit : (imm &&& 0x100000#64 != 0#64) = imm.getLsbD 20 := by bv_decide
  unfold cSelection selection cFirmware
  rw [bit]
  by_cases e : imm = 0x100002#64 <;> by_cases s : imm = 0x100003#64 <;>
    by_cases r : imm = 0x100004#64 <;> simp_all

def cCall (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (ip : Word) (kind : Request) : List Operation :=
  let wrapper := match kind with
    | .enter => IA64HelperEmitters.compiled_firmware_debug_enter host
    | .save => IA64HelperEmitters.compiled_firmware_debug_save host
    | .restore => IA64HelperEmitters.compiled_firmware_debug_restore host
    | .fpswa | .architecture => IA64HelperEmitters.compiled_fpswa_dispatch host
    | .pal => IA64HelperEmitters.compiled_pal_dispatch host
  let handles := if kind = .fpswa || kind = .architecture then [Ref.env]
    else [.systemIndex32 site, Ref.env, .i64 ip]
  let op := fun entry : IA64HelperEmitters.Operand =>
    Operand.mk entry.conversion (handles[entry.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map op).toList
    (wrapper.inputs.map op) wrapper.metadata

def call (abi : Abi) (site : Nat) (ip : Word) : Request → List Operation
  | .enter => IA64GenericTail.appendCall abi site [⟨.i32, .systemIndex32 site⟩]
      [⟨.ptr, .env⟩, ⟨.i64, .i64 ip⟩]
      ⟨"helper_info_firmware_debug_enter", "helper_firmware_debug_enter", "uint32_t (CPUArchState *, uint64_t)",
        "firmware_debug_enter", 306, 0⟩
  | .save => IA64GenericTail.appendCall abi site [⟨.i32, .systemIndex32 site⟩] [⟨.ptr, .env⟩]
      ⟨"helper_info_firmware_debug_save", "helper_firmware_debug_save", "uint32_t (CPUArchState *)",
        "firmware_debug_save", 50, 0⟩
  | .restore => IA64GenericTail.appendCall abi site [⟨.i32, .systemIndex32 site⟩] [⟨.ptr, .env⟩]
      ⟨"helper_info_firmware_debug_restore", "helper_firmware_debug_restore", "uint32_t (CPUArchState *)",
        "firmware_debug_restore", 50, 0⟩
  | .fpswa | .architecture => IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩]
      ⟨"helper_info_fpswa_dispatch", "helper_fpswa_dispatch", "void (CPUArchState *)",
        "fpswa_dispatch", 48, 0⟩
  | .pal => IA64GenericTail.appendCall abi site [⟨.i32, .systemIndex32 site⟩] [⟨.ptr, .env⟩]
      ⟨"helper_info_pal_dispatch", "helper_pal_dispatch", "uint32_t (CPUArchState *)",
        "pal_dispatch", 50, 0⟩

theorem callPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (ip : Word) (kind : Request) : cCall host abi site ip kind = call abi site ip kind := by
  cases host <;> cases kind <;> simp only [cCall, IA64GenericTail.callPublication] <;> rfl

def architectural (issue : Nat → IA64GenericTail.Helper → List GenericIR) (site : Nat)
    (i : IA64Tcg.Slot) : List GenericIR :=
  [.movI64 .ip (.literal i.ip)] ++
    issue site (.raiseException @BR@ i.ip i.imm (BitVec.ofNat 32 i.ri.val))

def firmware (request : Request) : Bool :=
  match request with | .enter | .save | .restore => true | _ => false

def body (issue : Nat → IA64GenericTail.Helper → List GenericIR) (request : List Operation)
    (complete : List GenericIR) (exit : List GenericIR) (o : SiteOptions) (site : Nat)
    (i : IA64Tcg.Slot) (kind : Request) : List GenericIR :=
  let ret := Ref.systemIndex32 site
  match kind with
  | .architecture => architectural issue site i
  | .fpswa => request.map .generic
  | .pal =>
      let resumed := Ref.systemIndex32 (site + 1)
      request.map .generic ++
        [.andI32 resumed ret 4, .brcondI32 true resumed 0 .breakResumed,
         if o.extract32 then .extractI32 ret ret 0 2 else .andI32 ret ret 3,
         .brcondI32 false ret 0 .breakContinue] ++ complete ++
        [.setLabel .breakResumed] ++ exit ++ [.setLabel .breakContinue]
  | .enter | .save | .restore =>
      request.map .generic ++ [.brcondI32 false ret 0 .breakArchitected] ++
        (if kind = .save then complete else exit) ++
        [.setLabel .breakArchitected] ++ architectural issue (site + 2) i

def successCode (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (site : Nat) (haveIC : Option Bool) (record track : Bool) (ip : Word) : List GenericIR :=
  let icLabel := Label.controlEnd site [false]
  let suppressLabel := Label.controlEnd site [true]
  let history : GenericIR := .stI64 (.literal (ip &&& ~~~15#64)) .iipa
  (if !record then [] else
    match haveIC with
    | some false => []
    | some true => [history]
    | none =>
      let ic := IA64GenericBookkeeping.TcgValue.guard icLabel
      [.andI64 ic .psr (.literal 0x2000), .brcondI64 false ic 0 icLabel, history, .setLabel icLabel]) ++
  (if track then
    let suppression := IA64GenericBookkeeping.TcgValue.suppression site
    [.ldI64 suppression .savedSuppression, .brcondI64 false suppression 0 suppressLabel] ++
      issue site .clearSuppression ++ [.setLabel suppressLabel]
  else [])

def extractRi (f : Options) (site : Nat) : List GenericIR :=
  let ri := IA64GenericBookkeeping.TcgValue.systemIndex64 site
  if f.extract 41 2 then [.extractI64 ri .psr 41 2]
  else if f.extract 0 43 then [.extractI64 ri .psr 0 43, .shrI64 ri ri 41]
  else if f.andImmediate 3 then
    [.shrI64 ri .psr 41, if f.extract 0 2 then .extractI64 ri ri 0 2 else .andI64 ri ri (.literal 3)]
  else [.shlI64 ri .psr 21, .shrI64 ri ri 62]

def cCompletedExit (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (site : Nat)
    (long stop : Bool) (i : IA64Tcg.Slot) : List GenericIR :=
  let c := flags.context
  let target := i.ip + 16
  let sourceSlot := if long then 2 else BitVec.ofNat 32 i.ri.val
  let ri := IA64GenericBookkeeping.TcgValue.systemIndex64 site
  let index := Label.systemIndex32 site
  successCode (cHelper host f) site none c.record c.trackSuppression i.ip ++
    (if c.trapDynamic || c.singleStepFlag || !(if c.virtualAddress then c.vaImplemented else c.paImplemented)
     then (IA64GenericTail.cEmitNativeRefs host f.abi (site + 1) (.i64 target) .cpuPsr
        i.ip ((sourceSlot &&& 3#32) <<< 2#32) 0 0).map .generic else []) ++
    [.st8I32 (if stop then 1 else 0) .groupStart] ++ extractRi f site ++
    [.extrlI64I32 index ri, .stTempI32 index .faultSlot,
     .andI64 .psr .psr (.literal (~~~(3#64 <<< 41#64))), .movI64 .ip (.literal target)] ++
    IA64GenericTail.cExit0.map .generic

def completedExit (f : Options) (flags : Flags) (site : Nat)
    (long stop : Bool) (i : IA64Tcg.Slot) : List GenericIR :=
  let c := flags.context
  let target := i.ip + 16
  let sourceSlot := if long then 2 else BitVec.ofNat 32 i.ri.val
  let ri := IA64GenericBookkeeping.TcgValue.systemIndex64 site
  let index := Label.systemIndex32 site
  successCode (helper f) site none c.record c.trackSuppression i.ip ++
    (if c.trapDynamic || c.singleStepFlag || !(if c.virtualAddress then c.vaImplemented else c.paImplemented)
     then (IA64GenericTail.emitNativeRefs f.abi (site + 1) (.i64 target) .cpuPsr
        i.ip (sourceSlot * 4) 0 0).map .generic else []) ++
    [.st8I32 (if stop then 1 else 0) .groupStart] ++ extractRi f site ++
    [.extrlI64I32 index ri, .stTempI32 index .faultSlot,
     .andI64 .psr .psr (.literal (~~~(3#64 <<< 41#64))), .movI64 .ip (.literal target), .generic (.exitTb 0)]

theorem completedExitPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (site : Nat) (long stop : Bool) (i : IA64Tcg.Slot) :
    cCompletedExit host f flags site long stop i = completedExit f flags site long stop i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  have slot (ri : Fin 3) : ((BitVec.ofNat 32 ri.val &&& 3#32) <<< 2#32) =
      BitVec.ofNat 32 ri.val * 4 := by
    obtain ⟨n, bound⟩ := ri
    have range : n = 0 ∨ n = 1 ∨ n = 2 := by omega
    rcases range with rfl | rfl | rfl <;> simp only [Fin.val_mk] <;> decide
  cases long <;> simp [cCompletedExit, completedExit, issue, IA64GenericTail.nativeRefsPublication,
    IA64GenericTail.cExit0, slot]

def cBody (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (o : SiteOptions)
    (site : Nat) (i : IA64Tcg.Slot) (long stop : Bool) : List GenericIR :=
  let route := cSelection o i.imm
  body (cHelper host f) (cCall host f.abi site i.ip route)
    (cCompletedExit host f flags (site + 4) long stop i) (IA64GenericTail.cExit0.map .generic)
    o site i route

def expectedBody (f : Options) (flags : Flags) (o : SiteOptions) (site : Nat) (i : IA64Tcg.Slot)
    (long stop : Bool) : List GenericIR :=
  let route := selection o i.imm
  body (helper f) (call f.abi site i.ip route)
    (completedExit f flags (site + 4) long stop i) [.generic (.exitTb 0)] o site i route

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (o : SiteOptions)
    (site : Nat) (i : IA64Tcg.Slot) (long stop : Bool) :
    cBody host f flags o site i long stop = expectedBody f flags o site i long stop := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, expectedBody, selectionPublication, callPublication, completedExitPublication,
    IA64GenericTail.cExit0, issue]

def hasSkip (i : IA64Tcg.Slot) (fact : Option Bool) : Bool :=
  i.qp != 0 && fact.isNone

def terminates (kind : Request) (i : IA64Tcg.Slot) (fact : Option Bool) : Bool :=
  fact != some false && (firmware kind || (kind == .architecture && !hasSkip i fact))

def adjustedIC (incoming : Option Bool) (fact : Option Bool) : Option Bool :=
  if fact = some false then incoming else none

def slotPrefix (flags : Flags) (i : IA64Tcg.Slot) : List Op :=
  let c := flags.context
  let slot := IA64Add.realSlot i.ri
  [.control (emitRI c.knownRI slot.number), .control (emitDebug c.debugDynamic c.debugFlag ⟨i.ip, slot.number⟩)] ++
    (if c.trackSuppression then [.storeSuppressionMaskFromPsr] else [])

def nativeCode (flags : Flags) (i : IA64Tcg.Slot) (long : Bool) : List Op :=
  let c := flags.context
  NativeRegisterEmission.completionOp (IA64Slot.emitNative ⟨0, 0, 0, 0, 0, false⟩ false
    c.trapDynamic c.singleStepFlag c.virtualAddress c.vaImplemented c.paImplemented i.ip (IA64Add.realSlot i.ri) long)

def specNativeCode (flags : Flags) (i : IA64Tcg.Slot) (long : Bool) : List Op :=
  let c := flags.context
  let slot := IA64Add.realSlot i.ri
  let next := IA64Slot.SDM.successor i.ip slot long
  let sourceSlot := if long && slot.number == 1 then 2 else slot.number
  if c.trapDynamic || c.singleStepFlag || !(if c.virtualAddress then c.vaImplemented else c.paImplemented) then
    [.call (.checkNativeTraps next.bundle i.ip ((4 * sourceSlot + next.slot).setWidth 32) 0 0 .cpuPsr)]
  else []

theorem nativeCodePublication (flags : Flags) (i : IA64Tcg.Slot) (long : Bool) :
    nativeCode flags i long = specNativeCode flags i long := by
  dsimp only [nativeCode, specNativeCode]
  generalize IA64Add.realSlot i.ri = s
  by_cases gate : (flags.context.trapDynamic || flags.context.singleStepFlag ||
      !(if flags.context.virtualAddress then flags.context.vaImplemented else flags.context.paImplemented)) = true
  · cases s <;> cases long <;> simp only [IA64Slot.emitNative, gate, if_true] <;> rfl
  · simp only [IA64Slot.emitNative, gate, if_false, NativeRegisterEmission.completionOp, Bool.false_eq_true]

def footer (flags : Flags) (i : IA64Tcg.Slot) (long stop : Bool) : List Op :=
  let next := IA64Slot.SDM.successor i.ip (IA64Add.realSlot i.ri) long
  if flags.context.trackSuppression then
    [.control (emitGroupAtExit stop), .storeFaultSlot (next.slot.setWidth 32),
      if flags.irqDefer then .exitTbNullZero else .lookupAndGotoPtr] else []

def program (flags : Flags) (i : IA64Tcg.Slot) (long stop : Bool)
    (fact : Option Bool) (forKind : Request) (conditional native : List Op) : List Op :=
  let c := flags.context
  let slot := IA64Add.realSlot i.ri
  slotPrefix flags i ++
    (if terminates forKind i fact then
      if hasSkip i fact then conditional.dropLast else conditional
    else
      conditional ++ [.control (emitSuccess (adjustedIC c.knownIC fact) c.record c.trackSuppression i.ip)] ++
        native ++ [.control (emitAdvance (some slot.number) i.ip slot long)] ++ footer flags i long stop)

def cProgram (flags : Flags) (i : IA64Tcg.Slot) (long stop : Bool) (o : SiteOptions) : List Op :=
  program flags i long stop (NativeRegisterEmission.cFact flags.zero flags.one i.qp)
    (cSelection o i.imm) (NativeRegisterEmission.cI24Body i flags.zero flags.one)
    (nativeCode flags i long)

def specProgram (flags : Flags) (i : IA64Tcg.Slot) (long stop : Bool) (o : SiteOptions) : List Op :=
  let fact := NativeRegisterEmission.specFact flags.zero flags.one i.qp
  program flags i long stop fact (selection o i.imm)
    (NativeRegisterEmission.i24Body i.qp i.imm fact) (specNativeCode flags i long)

theorem programPublication (flags : Flags) (i : IA64Tcg.Slot) (long stop : Bool) (o : SiteOptions) :
    cProgram flags i long stop o = specProgram flags i long stop o := by
  simp [cProgram, specProgram, NativeRegisterEmission.cachedQualifier_matches,
    NativeRegisterEmission.i24Body_matches, selectionPublication, nativeCodePublication]

def cLower (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (o : SiteOptions)
    (i : IA64Tcg.Slot) (long stop : Bool) (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody host f flags o (32 * site) i long stop)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (32 * site) op

def lower (f : Options) (flags : Flags) (o : SiteOptions)
    (i : IA64Tcg.Slot) (long stop : Bool) (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (expectedBody f flags o (32 * site) i long stop)
  | _ => NativeRegisterEmission.lower f.toGenericOptions (32 * site) op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (o : SiteOptions)
    (i : IA64Tcg.Slot) (long stop : Bool) (site : Nat) (op : LinearOp) :
    cLower host f flags o i long stop site op = lower f flags o i long stop site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i k
  cases k <;> simp [cLower, lower, bodyPublication, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (o : SiteOptions)
    (i : IA64Tcg.Slot) (long stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f flags o i long stop) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask (cProgram flags i long stop o))

def slot (f : Options) (flags : Flags) (o : SiteOptions)
    (i : IA64Tcg.Slot) (long stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f flags o i long stop) 0
    (NativeRegisterEmission.linear 0x28e000000000 (specProgram flags i long stop o))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (o : SiteOptions)
    (i : IA64Tcg.Slot) (long stop : Bool) :
    cSlot host f flags o i long stop = slot f flags o i long stop := by
  have lowered := funext (fun site => funext (fun op => lowerPublication host f flags o i long stop site op))
  simp [cSlot, slot, programPublication, lowered]
  rfl

open NativeRegisterEmission

private theorem advanceAllSupported (known : Option Word) (ip : Word)
    (physical : IA64Slot.Slot) (long : Bool) : SupportedEffect (emitAdvance known ip physical long) := by
  cases long
  · exact advanceSupported known ip physical
  · intro index path op mem
    cases physical with
    | first => exact knownSupported known 1 index path op mem
    | second | third =>
      change op ∈ linearEffect index (false :: path) (emitRI known 0) ++
        [LinearOp.write64 .ip (.literal (ip + 16))] at mem
      simp only [List.mem_append, List.mem_singleton] at mem
      rcases mem with ri | rfl
      · exact knownSupported known 0 _ _ _ ri
      · intro options site
        rfl

private theorem prefixSupported (flags : Flags) (i : IA64Tcg.Slot) : SupportedOps (slotPrefix flags i) := by
  have pre : SupportedOps [.control (emitRI flags.context.knownRI (IA64Add.realSlot i.ri).number),
      .control (emitDebug flags.context.debugDynamic flags.context.debugFlag ⟨i.ip, (IA64Add.realSlot i.ri).number⟩)] := by
    intro op mem atOp raw selected
    simp [List.mem_cons] at mem
    rcases mem with rfl | rfl
    · exact knownSupported _ _ atOp [] raw selected
    · exact debugSupported _ _ _ atOp [] raw selected
  have keep : SupportedOps (if flags.context.trackSuppression then [.storeSuppressionMaskFromPsr] else []) := by
    intro op mem atOp raw selected options site
    split at mem <;> simp_all [linearOne] <;> rfl
  exact supportedAppend.mpr ⟨pre, keep⟩

private theorem footerSupported (flags : Flags) (i : IA64Tcg.Slot) (long stop : Bool) :
    SupportedOps (footer flags i long stop) := by
  unfold footer
  dsimp only
  intro op mem atOp raw selected opts site
  split at mem <;> simp [List.mem_cons] at mem
  rcases mem with rfl | rfl | rfl
  · exact groupSupported stop atOp [] raw selected opts site
  · simp [linearOne] at selected
    subst raw
    rfl
  · cases defer : flags.irqDefer <;> simp [defer, linearOne] at selected <;> subst raw <;> rfl

private theorem programSupported (flags : Flags) (i : IA64Tcg.Slot) (long stop : Bool) (o : SiteOptions) :
    SupportedOps (specProgram flags i long stop o) := by
  have native : SupportedOps (specNativeCode flags i long) := by
    intro op mem atOp raw selected opts site
    dsimp only [specNativeCode] at mem
    split at mem <;> simp_all [linearOne] <;> rfl
  have conditional := supportedBody i.qp i.imm (specFact flags.zero flags.one i.qp)
  have drop : SupportedOps ((i24Body i.qp i.imm (specFact flags.zero flags.one i.qp)).dropLast) := by
    intro op mem atOp raw selected
    exact conditional op (List.dropLast_subset _ mem) atOp raw selected
  simp only [specProgram, program, supportedAppend]
  refine ⟨prefixSupported _ _, ?_⟩
  split
  · split
    · exact drop
    · exact conditional
  · simp only [supportedAppend]
    exact ⟨⟨⟨⟨conditional, supportedControl _ (successSupported _ _ _ _)⟩, native⟩,
      supportedControl _ (advanceAllSupported _ _ _ _)⟩, footerSupported _ _ _ _⟩

private theorem lowerSupported (f : Options) (flags : Flags) (o : SiteOptions) (i : IA64Tcg.Slot)
    (long stop : Bool) (site : Nat) (op : LinearOp) (ok : Supported op) :
    (lower f flags o i long stop site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (32 * site)
  rename_i k
  cases k <;> rfl

private theorem publishTotal (f : Options) (flags : Flags) (o : SiteOptions) (i : IA64Tcg.Slot)
    (long stop : Bool) (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, Supported op) :
    (publish (lower f flags o i long stop) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f flags o i long stop site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f flags o i long stop site hd <;>
      cases t : publish (lower f flags o i long stop) (site + 1) tl <;> simp_all [publish]

theorem slotTotal (f : Options) (flags : Flags) (o : SiteOptions) (i : IA64Tcg.Slot) (long stop : Bool) :
    (slot f flags o i long stop).isSome = true := by
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  exact programSupported flags i long stop o op (List.fst_mem_of_mem_zipIdx item) atOp raw selected

def mlx (low : Word) (index : BitVec 2) : Bool :=
  (decide (templateBits low = 4 ∨ templateBits low = 5)) && index == 1

def completeIndex (low : Word) (index : BitVec 2) : BitVec 2 :=
  if mlx low index then 2 else index

def actualWire (low high ip : Word) (index : BitVec 2) : Observation :=
  FullDecodeImplementation.cBundle FullDecodeImplementation.remainingBREAK FullDecodeImplementation.pairBREAK
    low high ip index

def specWire (low high ip : Word) (index : BitVec 2) : Observation :=
  FullDecodeImplementation.expectedBreakBundle FullDecodeImplementation.expectedBREAK
    FullDecodeImplementation.expectedBreakLong low high ip index

def projected (wire : Observation) : IA64Tcg.Slot :=
  {IA64Add.projectedADD wire with imm := wire.extractLsb' 82 64}

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (o : SiteOptions)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := actualWire low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags o (projected wire) (mlx low index)
      (FullDecodeImplementation.cStop (templateBits low) (completeIndex low index))
  else none

def bundle (f : Options) (flags : Flags) (o : SiteOptions)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := specWire low high ip index
  if wire.getLsbD 394 then
    slot f flags o (projected wire) (mlx low index)
      (IA64Add.templateAddStop (templateBits low) (completeIndex low index))
  else none

def Contract : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (o : SiteOptions)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags o low high ip index
  actual = bundle f flags o low high ip index ∧
    ((specWire low high ip index).getLsbD 394 = true → actual.isSome = true)

theorem bundlePublication : Contract := by
  intro host f flags o low high ip index
  have wire : actualWire low high ip index = specWire low high ip index :=
    FullDecodeImplementation.remainingBREAK_bundle low high ip index
  by_cases live : (specWire low high ip index).getLsbD 394 = true
  · have valid : validTemplate (templateBits low) = true := by
      cases h : validTemplate (templateBits low)
      · simp [specWire, FullDecodeImplementation.expectedBreakBundle, h] at live
      · rfl
    have stop := IA64Add.emittedStop_matches (templateBits low) (completeIndex low index) valid
    simp only [cBundle, bundle, wire, live, if_true, stop, slotPublication, slotTotal, and_self, implies_true]
  · simp only [cBundle, bundle, wire, if_neg live]
    exact ⟨True.intro, fun h => False.elim (live h)⟩

end BreakSelectedEmission
