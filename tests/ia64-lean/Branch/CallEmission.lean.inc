/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

inductive CallKind where
  | direct (long : Bool)
  | indirect (target : Fin 8)
  deriving DecidableEq

def CallKind.long : CallKind → Bool
  | .direct long => long
  | .indirect _ => false

def cRseCall (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (link : Fin 8) (nextIp : Word) (target : Ref) : List Operation :=
  let wrapper := IA64HelperEmitters.compiled_br_call_rse host
  let handles := [Ref.env, .i32 (BitVec.ofNat 32 link.val), .i64 nextIp, target]
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map operand).toList (wrapper.inputs.map operand) wrapper.metadata

def rseCall (abi : Abi) (site : Nat) (link : Fin 8) (nextIp : Word) (target : Ref) : List Operation :=
  appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i32, .i32 (BitVec.ofNat 32 link.val)⟩,
    ⟨.i64, .i64 nextIp⟩, ⟨.i64, target⟩]
    ⟨"helper_info_br_call_rse", "helper_br_call_rse",
     "void (CPUArchState *, uint32_t, uint64_t, uint64_t)", "br_call_rse", 18608, 0⟩

theorem rseCallPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (link : Fin 8) (nextIp : Word) (target : Ref) :
    cRseCall host abi site link nextIp target = rseCall abi site link nextIp target := by
  cases host <;> simp only [cRseCall, callPublication] <;> rfl

-- Stacked NaT knowledge is invalidated before the direct-edge guard.
def afterCall (c : CompleteInputs) : CompleteInputs :=
  let chaining := { c.chaining with
    knownClear := false
    natSafe := c.cplKnown && !c.exitAfterBundle && !c.trackSuppression }
  { c with chaining := chaining }

def cAfterCall (c : CompleteInputs) : CompleteInputs :=
  let loMask := ~~~((1#64 <<< @STACKED_BASE@#64) - 1)
  let low := c.callNatKnownClear0 &&& ~~~loMask
  let high := c.callNatKnownClear1 &&& ~~~(-1 : Word)
  let chaining := {c.chaining with
    knownClear := (low == -1) && (high == -1)
    natSafe := c.cplKnown && !c.exitAfterBundle && !c.trackSuppression}
  {c with chaining := chaining}

theorem callNatGuard (c : CompleteInputs) : cAfterCall c = afterCall c := by
  simp [cAfterCall, afterCall]

def cCallBody (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CallKind) (link : Fin 8) (c : CompleteInputs) : CompleteResult :=
  let nextIp := c.sourceIp + @BUNDLE_SIZE@#64
  let ip := moveIR .ip (.literal c.sourceIp)
  match kind with
  | .direct _ =>
    let linkFrame := (cRseCall host abi (16 * site + 13) link nextIp
      (.i64 (c.sourceIp + c.displacement))).map GenericIR.generic
    let taken := cCompleteDirect host abi site (cAfterCall c)
    { taken with exit := {taken.exit with code := ip ++ linkFrame ++ taken.exit.code} }
  | .indirect reg =>
    let saved := moveIR (.branchTarget site) (.br reg)
    let linkFrame := (cRseCall host abi (16 * site + 13) link nextIp
      (.branchTarget site)).map GenericIR.generic
    let psr := if c.savedPsr then [.ldI64 (.savedTrapPsr site) .savedPsr] else []
    let native := (cEmitNativeRefs host abi (16 * site + 1) .cpuIp
      (if c.savedPsr then .savedTrapPsr site else .cpuPsr)
      c.sourceIp ((c.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32)
      (1#32 <<< @TAKEN_SHIFT@#32) 0).map GenericIR.generic
    let tail := [.st8I32 1 .groupStart] ++ extractRi c.extract @RI_SHIFT@ ++
      [.extrlI64I32 2 (.guard 1), .stTempI32 2 .faultSlot] ++
      andIR .psr .psr (~~~(3#64 <<< @RI_SHIFT@#64)) ++
      (cExit host abi (16 * site + 2) c.chaining.exitOptions).map GenericIR.generic
    let code := saved ++ ip ++ linkFrame ++ cSuccess host abi (16 * site) c ++ psr ++ native ++ tail
    ⟨!c.hasSkip, ⟨c.chaining.allocated.val, code⟩⟩

def callBody (abi : Abi) (site : Nat) (kind : CallKind) (link : Fin 8)
    (c : CompleteInputs) : CompleteResult :=
  let resumeIp := c.sourceIp + 16
  let ip := GenericIR.movI64 .ip (.literal c.sourceIp)
  match kind with
  | .direct _ =>
    let restore := (rseCall abi (16 * site + 13) link resumeIp
      (.i64 (c.sourceIp + c.displacement))).map GenericIR.generic
    let taken := completeDirect abi site (afterCall c)
    ⟨!c.hasSkip, ⟨taken.exit.allocated, ip :: restore ++ taken.exit.code⟩⟩
  | .indirect reg =>
    let save := GenericIR.movI64 (.branchTarget site) (.br reg)
    let restore := (rseCall abi (16 * site + 13) link resumeIp (.branchTarget site)).map
      GenericIR.generic
    let psr := if c.savedPsr then [.ldI64 (.savedTrapPsr site) .savedPsr] else []
    let native := (emitNativeRefs abi (16 * site + 1) .cpuIp
      (if c.savedPsr then .savedTrapPsr site else .cpuPsr) c.sourceIp
      ((c.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32) 1 0).map GenericIR.generic
    let code := [save, ip] ++ restore ++ success abi (16 * site) c ++ psr ++ native ++
      [.st8I32 1 .groupStart] ++ extractRi c.extract 41 ++
      [.extrlI64I32 2 (.guard 1), .stTempI32 2 .faultSlot,
       .andI64 .psr .psr (.literal (~~~(3#64 <<< 41#64)))] ++
      (exit abi (16 * site + 2) c.chaining.exitOptions).map GenericIR.generic
    ⟨!c.hasSkip, ⟨c.chaining.allocated.val, code⟩⟩

theorem callBodyPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CallKind) (link : Fin 8) (c : CompleteInputs) :
    cCallBody host abi site kind link c = callBody abi site kind link c := by
  cases kind with
  | direct long =>
    simp [cCallBody, callBody, rseCallPublication, directGeneratorPublication, moveIR, completeDirect, afterCall, callNatGuard]
  | indirect reg =>
    have mask : plainAndMask (~~~(3#64 <<< 41#64)) := by unfold plainAndMask; decide
    simp only [cCallBody, callBody]
    rw [andIR_plain _ _ _ mask]
    simp [rseCallPublication, nativeRefsPublication, successPublication, exitPublication,
      moveIR, List.append_assoc]

def cCallCore (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CallKind) (link : Fin 8) (x : PrepareInputs) : CompleteResult :=
  if kind.long && decide ((x.cpuid4 &&& (1#64 <<< @LB_SHIFT@#64)) = 0) then
    let c := x.complete
    let fault := cEmitHelper host abi (16 * site + 4)
      (.raiseException @ILLEGAL@ c.sourceIp x.raw (x.slot.zeroExtend 32))
    ⟨true, ⟨c.chaining.allocated.val, moveIR .ip (.literal c.sourceIp) ++ fault.map GenericIR.generic⟩⟩
  else cConditioned host abi site x false (cCallBody host abi site kind link)

def callCore (abi : Abi) (site : Nat) (kind : CallKind) (link : Fin 8)
    (x : PrepareInputs) : CompleteResult :=
  if kind.long && !x.cpuid4.getLsbD 0 then
    let c := x.complete
    let fault := emitHelper abi (16 * site + 4) (.raiseException 2 c.sourceIp x.raw (x.slot.zeroExtend 32))
    ⟨true, ⟨c.chaining.allocated.val, .movI64 .ip (.literal c.sourceIp) :: fault.map GenericIR.generic⟩⟩
  else conditioned abi site x false (callBody abi site kind link)

theorem callCorePublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CallKind) (link : Fin 8) (x : PrepareInputs) :
    cCallCore host abi site kind link x = callCore abi site kind link x := by
  have lb (features : Word) : decide ((features &&& (1#64 <<< 0#64)) = 0) =
      !features.getLsbD 0 := by bv_decide
  have bodyReturns (c : CompleteInputs) : (callBody abi site kind link c).noReturn = !c.hasSkip := by
    cases kind <;> rfl
  simp only [cCallCore, callCore, lb, helperPublication,
    conditionedPublication host abi site x false _ _ (callBodyPublication host abi site kind link)
      bodyReturns]
  simp [moveIR]

def cCallSelected (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CallKind) (link : Fin 8) (x : SelectedInputs) : CompleteResult :=
  cEnvelope host abi site x (cCallCore host abi site kind link (enter x.prepare))

def callSelected (abi : Abi) (site : Nat) (kind : CallKind) (link : Fin 8)
    (x : SelectedInputs) : CompleteResult :=
  envelope abi site x (callCore abi site kind link (enter x.prepare))

theorem callSelectedPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CallKind) (link : Fin 8) (x : SelectedInputs) :
    cCallSelected host abi site kind link x = callSelected abi site kind link x := by
  simp [cCallSelected, callSelected, callCorePublication, envelopePublication]

end IA64Branch.ChainEmission
