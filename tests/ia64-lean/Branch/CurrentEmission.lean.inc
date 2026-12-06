/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

inductive CurrentKind where
  | ia | ret
  deriving DecidableEq

def cCurrentHelper (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CurrentKind) (reg : Fin 8) (ip : Word) (slot : BitVec 8) : List Operation :=
  let wrapper := match kind with
    | .ia => IA64HelperEmitters.compiled_br_ia host
    | .ret => IA64HelperEmitters.compiled_br_ret_rse host
  let handles := [Ref.env, .i32 (BitVec.ofNat 32 reg.val), .i64 ip, .i32 (slot.zeroExtend 32)]
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map operand).toList (wrapper.inputs.map operand) wrapper.metadata

def currentHelper (abi : Abi) (site : Nat) (kind : CurrentKind) (reg : Fin 8)
    (ip : Word) (slot : BitVec 8) : List Operation :=
  let name := if kind = .ia then "br_ia" else "br_ret_rse"
  appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i32, .i32 (BitVec.ofNat 32 reg.val)⟩,
    ⟨.i64, .i64 ip⟩, ⟨.i32, .i32 (slot.zeroExtend 32)⟩]
    ⟨"helper_info_" ++ name, "helper_" ++ name, "void (CPUArchState *, uint32_t, uint64_t, uint32_t)",
     name, 10416, 0⟩

theorem currentHelperPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CurrentKind) (reg : Fin 8) (ip : Word) (slot : BitVec 8) :
    cCurrentHelper host abi site kind reg ip slot = currentHelper abi site kind reg ip slot := by
  cases host <;> cases kind <;> simp only [cCurrentHelper, callPublication] <;> rfl

def cCurrentBody (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CurrentKind) (reg : Fin 8) (slot : BitVec 8) (c : CompleteInputs) : CompleteResult :=
  let before := if kind = .ret then moveIR .ip (.literal c.sourceIp) else []
  let body := (cCurrentHelper host abi (16 * site + 13) kind reg c.sourceIp slot).map
    GenericIR.generic
  let tail := [.st8I32 1 .groupStart] ++ extractRi c.extract @RI_SHIFT@ ++
    [.extrlI64I32 2 (.guard 1), .stTempI32 2 .faultSlot] ++
      andIR .psr .psr (~~~(3#64 <<< @RI_SHIFT@#64)) ++
      (cExit host abi (16 * site + 2) c.chaining.exitOptions).map GenericIR.generic
  let code := before ++ body ++ cSuccess host abi (16 * site) c ++ tail
  ⟨!c.hasSkip, ⟨c.chaining.allocated.val, code⟩⟩

def currentBody (abi : Abi) (site : Nat) (kind : CurrentKind) (reg : Fin 8)
    (slot : BitVec 8) (c : CompleteInputs) : CompleteResult :=
  let before := if kind = .ret then [.movI64 .ip (.literal c.sourceIp)] else []
  let call := (currentHelper abi (16 * site + 13) kind reg c.sourceIp slot).map GenericIR.generic
  let code := before ++ call ++ success abi (16 * site) c ++
    [.st8I32 1 .groupStart] ++ extractRi c.extract 41 ++
    [.extrlI64I32 2 (.guard 1), .stTempI32 2 .faultSlot,
      .andI64 .psr .psr (.literal (~~~(3#64 <<< 41#64)))] ++
    (exit abi (16 * site + 2) c.chaining.exitOptions).map GenericIR.generic
  ⟨!c.hasSkip, ⟨c.chaining.allocated.val, code⟩⟩

theorem currentBodyPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CurrentKind) (reg : Fin 8) (slot : BitVec 8) (c : CompleteInputs) :
    cCurrentBody host abi site kind reg slot c = currentBody abi site kind reg slot c := by
  have mask : plainAndMask (~~~(3#64 <<< 41#64)) := by unfold plainAndMask; decide
  simp only [cCurrentBody, currentBody]
  rw [andIR_plain _ _ _ mask]
  simp [moveIR, currentHelperPublication, exitPublication, successPublication, List.append_assoc]

def afterQualifier (forgetsIC : Bool) (c : CompleteInputs) (skip : Bool) : CompleteInputs :=
  { c with
    hasSkip := skip
    knownIC := if forgetsIC then none else c.knownIC }

def cConditioned (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) (forgetsIC : Bool)
    (bodyOps : CompleteInputs → CompleteResult) : CompleteResult :=
  let c := x.complete
  let known := if x.knownZero.getLsbD x.qp.val then some false
    else if x.knownOne.getLsbD x.qp.val then some true else none
  if known = some false then
    ⟨false, ⟨c.chaining.allocated.val, cSuccess host abi (16 * site + 3) c⟩⟩
  else
    let skip := x.qp.val != 0 && !known.getD false
    let gate := if skip then [.brcondI64 false (.pr x.qp) 0 6] else []
    let active := afterQualifier forgetsIC c skip
    let result := bodyOps active
    let join := if result.noReturn then [] else
      .setLabel 6 :: cSuccess host abi (16 * site + 3) active
    ⟨result.noReturn, ⟨result.exit.allocated, gate ++ result.exit.code ++ join⟩⟩

def conditioned (abi : Abi) (site : Nat) (x : PrepareInputs) (forgetsIC : Bool)
    (bodyOps : CompleteInputs → CompleteResult) : CompleteResult :=
  let c := x.complete
  if x.knownZero.getLsbD x.qp.val then
    ⟨false, ⟨c.chaining.allocated.val, success abi (16 * site + 3) c⟩⟩
  else
    let skip := x.qp.val != 0 && !x.knownOne.getLsbD x.qp.val
    let active := afterQualifier forgetsIC c skip
    let result := bodyOps active
    let code := .brcondI64 false (.pr x.qp) 0 6 :: result.exit.code ++
      (.setLabel 6 :: success abi (16 * site + 3) active)
    if skip then ⟨false, ⟨result.exit.allocated, code⟩⟩ else ⟨true, result.exit⟩

theorem conditionedPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) (forgetsIC : Bool) (cBody body : CompleteInputs → CompleteResult)
    (bodyPublication : ∀ c, cBody c = body c)
    (bodyReturns : ∀ c, (body c).noReturn = !c.hasSkip) :
    cConditioned host abi site x forgetsIC cBody = conditioned abi site x forgetsIC body := by
  cases z : x.knownZero.getLsbD x.qp.val <;> cases o : x.knownOne.getLsbD x.qp.val <;>
    simp only [cConditioned, conditioned, bodyPublication, successPublication, z, o] <;>
    cases qp : (x.qp.val != 0) <;>
    simp [qp, bodyReturns, afterQualifier, List.append_assoc]

def cCurrentCore (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) (kind : CurrentKind) (reg : Fin 8) : CompleteResult :=
  cConditioned host abi site x (kind == .ia) (cCurrentBody host abi site kind reg x.slot)

def currentCore (abi : Abi) (site : Nat) (x : PrepareInputs) (kind : CurrentKind)
    (reg : Fin 8) : CompleteResult :=
  conditioned abi site x (kind == .ia) (currentBody abi site kind reg x.slot)

theorem currentCorePublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) (kind : CurrentKind) (reg : Fin 8) :
    cCurrentCore host abi site x kind reg = currentCore abi site x kind reg :=
  conditionedPublication host abi site x (kind == .ia) _ _
    (currentBodyPublication host abi site kind reg x.slot) (fun _ => rfl)

def cCurrentSelected (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CurrentKind) (reg : Fin 8) (x : SelectedInputs) : CompleteResult :=
  cEnvelope host abi site x (cCurrentCore host abi site (enter x.prepare) kind reg)

def currentSelected (abi : Abi) (site : Nat) (kind : CurrentKind) (reg : Fin 8)
    (x : SelectedInputs) : CompleteResult :=
  envelope abi site x (currentCore abi site (enter x.prepare) kind reg)

theorem currentSelectedPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CurrentKind) (reg : Fin 8) (x : SelectedInputs) :
    cCurrentSelected host abi site kind reg x = currentSelected abi site kind reg x := by
  simp [cCurrentSelected, currentSelected, currentCorePublication, envelopePublication]

end IA64Branch.ChainEmission
