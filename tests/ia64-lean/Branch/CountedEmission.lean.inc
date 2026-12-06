/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

inductive CountedKind where
  | cexit | wexit | wtop | ctop
  deriving DecidableEq

def cCountedHelper (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CountedKind) (qp : Fin 64) : List Operation :=
  let wrapper := match kind with
    | .cexit => IA64HelperEmitters.compiled_br_cexit host
    | .wexit => IA64HelperEmitters.compiled_br_wexit host
    | .wtop => IA64HelperEmitters.compiled_br_wtop host
    | .ctop => IA64HelperEmitters.compiled_br_ctop host
  let handles := [Ref.branchDecision site, .env, .i32 (BitVec.ofNat 32 qp.val)]
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map operand).toList (wrapper.inputs.map operand) wrapper.metadata

def countedHelper (abi : Abi) (site : Nat) (kind : CountedKind) (qp : Fin 64) :
    List Operation :=
  let name := match kind with
    | .cexit => "br_cexit"
    | .wexit => "br_wexit"
    | .wtop => "br_wtop"
    | .ctop => "br_ctop"
  let noQp := kind == .cexit || kind == .ctop
  let extra := if noQp then [] else [Operand.mk .i32 (.i32 (BitVec.ofNat 32 qp.val))]
  let signature := if noQp then "uint32_t (CPUArchState *)"
    else "uint32_t (CPUArchState *, uint32_t)"
  let typemask := if noQp then 50 else 178
  appendCall abi site [⟨.i32, .branchDecision site⟩] (Operand.mk .ptr .env :: extra)
    ⟨"helper_info_" ++ name, "helper_" ++ name, signature, name, typemask, 0⟩

theorem countedHelperPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CountedKind) (qp : Fin 64) :
    cCountedHelper host abi site kind qp = countedHelper abi site kind qp := by
  cases host <;> cases kind <;> simp only [cCountedHelper, callPublication] <;> rfl

def cCountedTaken (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) (kind : CountedKind) : Result :=
  let target := x.sourceIp + x.displacement
  match x.selfLoop.label with
  | some label =>
    if kind == .ctop && !x.exitAfterBundle &&
        target == x.selfLoop.bundleIp && x.sourceIp == x.selfLoop.bundleIp then
      let native := if x.nativeDynamic || x.singleStep || x.takenTrap ||
            !(if x.virtual then x.vaImplemented else x.paImplemented) then
        let slot := (x.knownRi.getD x.completionSlot).zeroExtend 32
        (if x.savedPsr then [.ldI64 (.savedTrapPsr (16 * site + 11)) .savedPsr] else []) ++
          (cEmitNativeRefs host abi (16 * site + 11) (.i64 target)
            (if x.savedPsr then .savedTrapPsr (16 * site + 11) else .cpuPsr)
            x.sourceIp ((slot &&& 3#32) <<< 2#32) (1#32 <<< @TAKEN_SHIFT@#32) 0).map
              GenericIR.generic
        else []
      let jump := [.brcondI64 false .selfBudget 0 9,
        .addI64 .selfBudget .selfBudget (.literal (-1))] ++
          cSuccess host abi (16 * site + 10) x ++ native ++
          cSetRi none 0 ++ [.brToPriorLabel label, .setLabel 9]
      let fallback := (cCompleteDirect host abi site {x with knownRi := some 0}).exit
      {fallback with code := jump ++ fallback.code}
    else (cCompleteDirect host abi site x).exit
  | none => (cCompleteDirect host abi site x).exit

def countedTaken (abi : Abi) (site : Nat) (x : CompleteInputs) (kind : CountedKind) : Result :=
  let target := x.sourceIp + x.displacement
  match x.selfLoop.label with
  | some label =>
    if kind == .ctop && !x.exitAfterBundle &&
        target == x.selfLoop.bundleIp && x.sourceIp == x.selfLoop.bundleIp then
      let native := if x.nativeDynamic || x.singleStep || x.takenTrap ||
            !(if x.virtual then x.vaImplemented else x.paImplemented) then
        let slot := (x.knownRi.getD x.completionSlot).zeroExtend 32
        (if x.savedPsr then [.ldI64 (.savedTrapPsr (16 * site + 11)) .savedPsr] else []) ++
          (emitNativeRefs abi (16 * site + 11) (.i64 target)
            (if x.savedPsr then .savedTrapPsr (16 * site + 11) else .cpuPsr)
            x.sourceIp ((slot &&& 3#32) <<< 2#32) 1 0).map GenericIR.generic
        else []
      let budget := [.brcondI64 false .selfBudget 0 9, .addI64 .selfBudget .selfBudget (.literal (-1))]
      let back := setRi none 0 ++ [.brToPriorLabel label, .setLabel 9]
      let ordinary := (completeDirect abi site {x with knownRi := some 0}).exit
      {ordinary with code := budget ++ success abi (16 * site + 10) x ++ native ++ back ++ ordinary.code}
    else (completeDirect abi site x).exit
  | none => (completeDirect abi site x).exit

theorem countedTakenPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) (kind : CountedKind) :
    cCountedTaken host abi site x kind = countedTaken abi site x kind := by
  cases label : x.selfLoop.label <;>
    simp [cCountedTaken, countedTaken, label, directGeneratorPublication,
      List.append_assoc, successPublication, nativeRefsPublication, setRiPublication]

-- The helper result selects the taken stream or its local not-taken label.
def cCountedBody (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) (kind : CountedKind) (qp : Fin 64) : CompleteResult :=
  let callSite := 16 * site + 9
  let taken := cCountedTaken host abi site x kind
  let code := (cCountedHelper host abi callSite kind qp).map GenericIR.generic ++
    [.brcondI32 false (.branchDecision callSite) 0 8] ++ taken.code ++ [.setLabel 8]
  ⟨false, {taken with code := code}⟩

def countedBody (abi : Abi) (site : Nat) (x : CompleteInputs)
    (kind : CountedKind) (qp : Fin 64) : CompleteResult :=
  let callSite := 16 * site + 9
  let taken := countedTaken abi site x kind
  let instructions := (countedHelper abi callSite kind qp).map GenericIR.generic ++
    (.brcondI32 false (.branchDecision callSite) 0 8 :: taken.code) ++ [.setLabel 8]
  ⟨false, ⟨taken.allocated, instructions⟩⟩

theorem countedGeneratorPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) (kind : CountedKind) (qp : Fin 64) :
    cCountedBody host abi site x kind qp = countedBody abi site x kind qp := by
  simp [cCountedBody, countedBody, countedHelperPublication, countedTakenPublication,
    List.append_assoc]

def cCountedCoreWith (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) (softwareGate : Bool)
    (bodyOps : CompleteInputs → Fin 64 → CompleteResult) : CompleteResult :=
  let c := x.complete
  let allocated := c.chaining.allocated.val
  let known := if x.knownZero.getLsbD x.qp.val then some false
    else if x.knownOne.getLsbD x.qp.val then some true else none
  let success := cSuccess host abi (16 * site + 3) c
  if softwareGate && known = some false then ⟨false, ⟨allocated, success⟩⟩ else
    let skip := softwareGate && x.qp.val != 0 && !known.getD false
    let guard := if skip then [.brcondI64 false (.pr x.qp) 0 6] else []
    let body :=
      if x.slot != 2 then
        let call := cEmitHelper host abi (16 * site + 4)
          (.raiseException @ILLEGAL@ c.sourceIp x.raw (x.slot.zeroExtend 32))
        ⟨!skip, ⟨allocated, moveIR .ip (.literal c.sourceIp) ++ call.map GenericIR.generic⟩⟩
      else bodyOps c x.qp
    let last := if body.noReturn then [] else (if skip then [.setLabel 6] else []) ++ success
    ⟨body.noReturn, ⟨body.exit.allocated, guard ++ body.exit.code ++ last⟩⟩

def countedCoreWith (abi : Abi) (site : Nat) (x : PrepareInputs) (softwareGate : Bool)
    (bodyOps : CompleteInputs → Fin 64 → CompleteResult) :
    CompleteResult :=
  let c := x.complete
  let slots := c.chaining.allocated.val
  let note := success abi (16 * site + 3) c
  if softwareGate && x.knownZero.getLsbD x.qp.val then ⟨false, ⟨slots, note⟩⟩ else
    let skip := softwareGate && x.qp.val != 0 && !x.knownOne.getLsbD x.qp.val
    let before := if skip then [.brcondI64 false (.pr x.qp) 0 6] else []
    let join := (if skip then [.setLabel 6] else []) ++ note
    if x.slot = 2 then
      let taken := (bodyOps c x.qp).exit
      ⟨false, ⟨taken.allocated, before ++ taken.code ++ join⟩⟩
    else
      let request := emitHelper abi (16 * site + 4)
        (.raiseException 2 c.sourceIp x.raw (x.slot.zeroExtend 32))
      let fault := .movI64 .ip (.literal c.sourceIp) :: request.map GenericIR.generic
      ⟨!skip, ⟨slots, before ++ fault ++ (if skip then join else [])⟩⟩

theorem countedCoreWithPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) (softwareGate : Bool)
    (cBody body : CompleteInputs → Fin 64 → CompleteResult)
    (bodyPublication : ∀ complete qp, cBody complete qp = body complete qp)
    (bodyContinues : ∀ complete qp, (body complete qp).noReturn = false) :
    cCountedCoreWith host abi site x softwareGate cBody =
      countedCoreWith abi site x softwareGate body := by
  cases softwareGate <;> cases zero : x.knownZero.getLsbD x.qp.val <;>
    cases one : x.knownOne.getLsbD x.qp.val <;>
    simp only [cCountedCoreWith, countedCoreWith, zero, one, successPublication,
      helperPublication, bodyPublication] <;>
    by_cases placed : x.slot = 2#8 <;> cases live : (x.qp.val != 0) <;>
    simp [placed, live, moveIR, bodyContinues, List.append_assoc]

def cCountedCore (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) (kind : CountedKind) : CompleteResult :=
  cCountedCoreWith host abi site x (kind == .cexit || kind == .ctop)
    (fun complete qp => cCountedBody host abi site complete kind qp)

def countedCore (abi : Abi) (site : Nat) (x : PrepareInputs) (kind : CountedKind) :
    CompleteResult :=
  countedCoreWith abi site x (kind == .cexit || kind == .ctop)
    (fun complete qp => countedBody abi site complete kind qp)

theorem countedCorePublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) (kind : CountedKind) :
    cCountedCore host abi site x kind = countedCore abi site x kind :=
  countedCoreWithPublication host abi site x (kind == .cexit || kind == .ctop) _ _
    (fun complete qp => countedGeneratorPublication host abi site complete kind qp) (fun _ _ => rfl)

-- Rotating branches rewrite the stacked-register view, which prevents
-- direct TB chaining on their taken edges.
def enterCounted (x : PrepareInputs) : PrepareInputs :=
  let y := enter x
  let c := y.complete
  { y with complete := {c with chaining := {c.chaining with natSafe := false}} }

def cCountedSelected (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CountedKind) (x : SelectedInputs) : CompleteResult :=
  cEnvelope host abi site x (cCountedCore host abi site (enterCounted x.prepare) kind)

def countedSelected (abi : Abi) (site : Nat) (kind : CountedKind) (x : SelectedInputs) :
    CompleteResult :=
  envelope abi site x (countedCore abi site (enterCounted x.prepare) kind)

theorem countedSelectedPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : CountedKind) (x : SelectedInputs) :
    cCountedSelected host abi site kind x = countedSelected abi site kind x := by
  simp [cCountedSelected, countedSelected, countedCorePublication, envelopePublication]

end IA64Branch.ChainEmission
