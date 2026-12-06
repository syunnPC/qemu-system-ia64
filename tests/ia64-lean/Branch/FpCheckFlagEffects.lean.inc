/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.FpsrEffects

open IA64Branch.ChainEmission (Word)
open IA64Branch.FpStatusPublication (Operands)
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi Operand Operation Ref)

def flags (fpsr : Word) (field : BitVec 2) : BitVec 6 :=
  (status fpsr field).extractLsb' 7 6

-- SDM Vol. 3 F14. The FPSR flag and trap masks are independent
-- of the branch metadata and the signed bundle-relative target.
def mustBranch (fpsr : Word) (field : BitVec 2) : Bool :=
  let current := flags fpsr field
  let disabledTraps := fpsr.extractLsb' 0 6
  let main := flags fpsr 0
  current &&& ~~~disabledTraps != 0 || current &&& ~~~main != 0

def cFlags (fpsr : Word) (field : BitVec 32) : Word :=
  (fpsr >>> (cShift field + 7)) &&& 0x3f

def cCheck (fpsr : Word) (field : BitVec 32) : Word :=
  let flag := cFlags fpsr field
  let traps := fpsr &&& 0x3f
  let main := cFlags fpsr 0
  if flag &&& ~~~traps != 0 || flag &&& ~~~main != 0 then 1 else 0

theorem checkRefines (fpsr : Word) (field : BitVec 32) :
    cCheck fpsr field = if mustBranch fpsr (field.extractLsb' 0 2) then 1 else 0 := by
  have low := shiftLow field
  unfold cCheck
  simp only [cFlags, low]
  generalize field.extractLsb' 0 2 = sf
  have fields : sf = 0 ∨ sf = 1 ∨ sf = 2 ∨ sf = 3 := by bv_decide
  rcases fields with h | h | h | h <;>
    simp only [h, cShift, mustBranch, flags, status] <;> bv_decide

def executeCheck (s : State) (temps : Temps) : List Operation → Option (Ref × Word)
  | [] => none
  | .extuI32I64 dst src :: rest =>
    executeCheck s (fun q => if q = dst then readRef temps src else temps q) rest
  | .call [out] [env, field] desc :: rest =>
    if desc.label = "fchkf" ∧ readRef temps env.ref = .env then
      (argument temps field.ref).map (fun sf => (out.ref, cCheck s.fpsr sf))
    else executeCheck s temps rest
  | _ :: rest => executeCheck s temps rest

open IA64Branch.FpStatusPublication (cCall callIR args outputs declaration callMatches)

theorem checkCallEffect (host : Host) (abi : Abi) (site : Nat) (s : State) (o : Operands) :
    executeCheck s id (cCall host abi site .checkFlags o) =
      some (.branchDecision site, if mustBranch s.fpsr (o.sf.extractLsb' 0 2) then 1 else 0) := by
  rw [callMatches]
  cases abi with
  | mk pointer64 layout evenI64 =>
    cases pointer64 <;> cases layout <;>
      simp [callIR, IA64GenericTail.appendCall, args, outputs, declaration,
        IA64GenericTail.needsExtension, IA64GenericTail.usesI32, executeCheck,
        argument, readRef, IA64HelperEmitters.expectedMetadata, checkRefines]

end IA64Branch.FpsrEffects

namespace IA64Branch.FpsrEffects

open IA64Branch.ChainEmission
open IA64Branch.FpStatusPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64GenericBookkeeping (GenericIR)
open FullDecodeSpec (Observation Slot aRecord aBundle aOpcode aBundleEncoding slotBits templateBits)
open FullDecodeImplementation

def displacement (raw : Slot) : Word :=
  ((raw.extractLsb' 36 1 ++ raw.extractLsb' 6 20) ++ 0#4).signExtend 64

private theorem displacementRecord (unit : FullDecodeSpec.UnitCode) (raw : Slot)
    (ip : Word) (index : BitVec 8) :
    cLongImmediate (aRecord (.fStatus 8) unit raw ip index) = displacement raw := by
  have recordField (tail : BitVec 194) (qp dst a b : BitVec 8) :
      cLongImmediate (1#1 ++ unit.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index ++
        qp ++ dst ++ a ++ b ++ tail) = tail.extractLsb' 82 64 := by
    dsimp only [cLongImmediate]
    bv_decide
  dsimp only [aRecord]
  rw [recordField]
  dsimp only [FullDecodeSpec.aRecordTail]
  have value : FullDecodeSpec.aImm (.fStatus 8) raw = displacement raw := by rfl
  rw [value]
  generalize displacement raw = imm
  bv_decide

theorem rawDisplacement (low high ip : Word) (index : BitVec 2)
    (admitted : legal .checkFlags low high index) :
    cLongImmediate (expectedBundle .checkFlags low high ip index) = displacement (slotBits low high index) := by
  obtain ⟨valid, bound, unit, row⟩ := admitted
  unfold expectedBundle aBundle
  simp only [valid, bound, true_and, if_true, decide_true]
  unfold aOpcode
  rw [if_pos ⟨unit, row⟩]
  exact displacementRecord _ _ _ _

def emittedBranch (host : Host) (abi : Abi) (site : Nat) (d : CompleteInputs)
    (body : List Op) : Prop :=
  ∃ before after,
    body = before ++ [.brcondI64 false (.branchDecision (16 * site + 9)) 0 (16 * site + 10)] ++
      (cCompleteDirect host abi site d).exit.code ++ [.setLabel (16 * site + 10)] ++ after

theorem checkedBranchBody (host : Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) (o : Operands) :
    let d := (enter x.prepare).complete
    let skip := x.prepare.qp.val != 0 && !x.prepare.knownOne.getLsbD x.prepare.qp.val
    let code := (cEmit host abi site .checkFlags o x).exit.code
    x.prepare.knownZero.getLsbD x.prepare.qp.val = false →
      emittedBranch host abi site {d with hasSkip := skip} code := by
  intro d skip code dead
  refine ⟨cPrefix host abi site x ++
      (if skip then [.brcondI64 false (.pr x.prepare.qp) 0 6] else []) ++
        (cCall host abi (16 * site + 9) .checkFlags o).map GenericIR.generic,
    (if skip then [.setLabel 6] else []) ++
      (cSuccess host abi (16 * site + 3) x.prepare.complete ++ cFallthrough host abi site x), ?_⟩
  simp only [code, cEmit, assemble, caller, d, skip, dead, Bool.false_eq_true,
    if_false, List.append_assoc]

end IA64Branch.FpsrEffects

namespace IA64Branch.FpsrEffects

open IA64Branch.ChainEmission
open IA64Branch.FpStatusPublication
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64GenericBookkeeping (GenericIR)
open FullDecodeSpec (Slot slotBits templateBits)

def observedTarget (branchValue : Option (IA64GenericTail.Ref × Word))
    (target : Word) (reaches : Bool) : Option Word :=
  if reaches then do
    let (_, value) ← branchValue
    if value = 0 then none else some target
  else none

def fchkPrepared (x : SelectedInputs) (low high ip : Word) (index : BitVec 2) : SelectedInputs :=
  let wire := expectedBundle .checkFlags low high ip index
  let p := prepareObservation x.prepare wire index .short
  let stop := IA64Branch.B1.sdmStop (templateBits low) index
  {x with prepare := p, stop := stop}

def fchkReached (selected : SelectedInputs) (pr : Fin 64 → Bool) : Bool :=
  let p := selected.prepare
  if p.knownZero.getLsbD p.qp.val then false
  else if p.qp = 0 then true
  else if p.knownOne.getLsbD p.qp.val then true
  else pr p.qp

theorem checkReaches (selected : SelectedInputs) (pr : Fin 64 → Bool)
    (facts : qualifiersSound selected pr) : fchkReached selected pr = pr selected.prepare.qp := by
  obtain ⟨p0, clear, set⟩ := facts
  unfold fchkReached
  dsimp only
  by_cases dead : selected.prepare.knownZero.getLsbD selected.prepare.qp.val = true
  · rw [if_pos dead, clear dead]
  · rw [if_neg dead]
    by_cases q0 : selected.prepare.qp = 0
    · rw [if_pos q0, q0, p0]
    · rw [if_neg q0]
      by_cases known : selected.prepare.knownOne.getLsbD selected.prepare.qp.val = true
      · rw [if_pos known, set known]
      · rw [if_neg known]

def recovery (p : PrepareInputs) : CompleteInputs :=
  {(enter p).complete with hasSkip := p.qp.val != 0 && !p.knownOne.getLsbD p.qp.val}

def checkPacket (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs)
    (o : Operands) : List Op :=
  let p := x.prepare
  let skip := p.qp.val != 0 && !p.knownOne.getLsbD p.qp.val
  if p.knownZero.getLsbD p.qp.val then []
  else (if skip then [.brcondI64 false (.pr p.qp) 0 6] else []) ++
    (cCall host abi (16 * site + 9) .checkFlags o).map GenericIR.generic ++
    [.brcondI64 false (.branchDecision (16 * site + 9)) 0 (16 * site + 10)] ++
    (cCompleteDirect host abi site (recovery p)).exit.code ++
    [.setLabel (16 * site + 10)] ++ (if skip then [.setLabel 6] else [])

theorem checkFactors (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs)
    (o : Operands) :
    (cEmit host abi site .checkFlags o x).exit.code =
      cPrefix host abi site x ++ checkPacket host abi site x o ++
      (cSuccess host abi (16 * site + 3) x.prepare.complete ++ cFallthrough host abi site x) := by
  simp only [cEmit, assemble, caller, checkPacket, recovery, List.append_assoc]

theorem normalCheckSlot (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs)
    (low high ip fpsr : Word) (index : BitVec 2) (pr : Fin 64 → Bool)
    (assigned : legal .checkFlags low high index)
    (facts : qualifiersSound (fchkPrepared x low high ip index) pr) :
    let raw := slotBits low high index
    let s := withSlot fpsr ip index
    let y := fchkPrepared x low high ip index
    let recovered := recovery y.prepare
    let args := sdmOperands raw
    ∃ result : CompleteResult,
      cSlot host abi site .checkFlags x low high ip index = some result ∧
      result.exit.code = cPrefix host abi site y ++ checkPacket host abi site y args ++
        (cSuccess host abi (16 * site + 3) y.prepare.complete ++ cFallthrough host abi site y) ∧
      (fchkReached y pr = true → emittedBranch host abi site recovered result.exit.code) ∧
      (let q := raw.extractLsb' 0 6
       observedTarget (executeCheck s id (cCall host abi (16 * site + 9) .checkFlags args))
          (recovered.sourceIp + recovered.displacement) (fchkReached y pr) =
        if pr ⟨q.toNat, q.isLt⟩ && mustBranch fpsr (raw.extractLsb' 34 2) then
          some (ip + displacement raw)
        else none) := by
  dsimp only
  let y := fchkPrepared x low high ip index
  let args := sdmOperands (slotBits low high index)
  let r := recovery y.prepare
  let s := withSlot fpsr ip index
  refine ⟨cEmit host abi site .checkFlags args y, ?_, checkFactors host abi site y args, ?_, ?_⟩
  · rw [IA64Branch.FpStatusPublication.publication .checkFlags host abi site x low high ip index assigned]
    simp only [slot, rawOperands .checkFlags low high ip index assigned, emitMatches, y, fchkPrepared, args]
  · intro entered
    have live : y.prepare.knownZero.getLsbD y.prepare.qp.val = false := by
      cases h : y.prepare.knownZero.getLsbD y.prepare.qp.val
      · rfl
      · change fchkReached y pr = true at entered
        dsimp only [fchkReached] at entered
        rw [if_pos h] at entered
        contradiction
    exact checkedBranchBody host abi site y args live
  · have coords := rawCoordinates .checkFlags low high ip index assigned
    have pc : r.sourceIp = ip := coords.1
    have off : r.displacement = displacement (slotBits low high index) :=
      rawDisplacement low high ip index assigned
    have q : y.prepare.qp =
        ((slotBits low high index).extractLsb' 0 6).toFin := by
      apply Fin.ext
      exact congrArg BitVec.toNat coords.2.2
    have field : args.sf.extractLsb' 0 2 = (slotBits low high index).extractLsb' 34 2 := by
      unfold args sdmOperands
      generalize (slotBits low high index).extractLsb' 34 2 = f
      bv_decide
    change observedTarget (executeCheck s id (cCall host abi (16 * site + 9) .checkFlags args))
      (r.sourceIp + r.displacement) (fchkReached y pr) = _
    rw [checkCallEffect, checkReaches y pr facts, pc, off, field, q]
    let pred := pr ((slotBits low high index).extractLsb' 0 6).toFin
    let flag := mustBranch fpsr ((slotBits low high index).extractLsb' 34 2)
    let target := ip + displacement (slotBits low high index)
    change observedTarget (some (.branchDecision (16 * site + 9), if flag then 1 else 0)) target pred =
      (if pred && flag then some target else none)
    cases pred <;> cases flag <;> rfl

def CheckFamily : Prop :=
  legal .checkFlags 0x0c 0x1000 1 ∧
  ∀ (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs)
    (low high ip fpsr : Word) (index : BitVec 2) (pr : Fin 64 → Bool),
    legal .checkFlags low high index →
    qualifiersSound (fchkPrepared x low high ip index) pr →
    let raw := slotBits low high index
    let s := withSlot fpsr ip index
    let y := fchkPrepared x low high ip index
    let recovered := recovery y.prepare
    let args := sdmOperands raw
    ∃ result : CompleteResult,
      cSlot host abi site .checkFlags x low high ip index = some result ∧
      result.exit.code = cPrefix host abi site y ++ checkPacket host abi site y args ++
        (cSuccess host abi (16 * site + 3) y.prepare.complete ++ cFallthrough host abi site y) ∧
      (fchkReached y pr = true → emittedBranch host abi site recovered result.exit.code) ∧
      (let q := raw.extractLsb' 0 6
       observedTarget (executeCheck s id (cCall host abi (16 * site + 9) .checkFlags args))
          (recovered.sourceIp + recovered.displacement) (fchkReached y pr) =
        if pr ⟨q.toNat, q.isLt⟩ && mustBranch fpsr (raw.extractLsb' 34 2) then
          some (ip + displacement raw)
        else none)

-- Vol. 3 permits an optional speculation fault when FCHKF branching
-- is unimplemented. The implemented branch alternative is exercised
-- here, including the shared taken-branch/trap and sequential arm.
theorem checkFlagsFamily : CheckFamily := by
  constructor
  · unfold legal FullDecodeSpec.aBundleEncoding
    decide
  · exact normalCheckSlot

end IA64Branch.FpsrEffects
