/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

inductive BranchKind where
  | short | indirect (register : Fin 8) | long
  deriving DecidableEq

structure PrepareInputs where
  complete : CompleteInputs
  qp : Fin 64
  knownZero : Word
  knownOne : Word
  cpuid4 : Word
  raw : Word
  slot : BitVec 8
  kind : BranchKind

def cCore (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) : CompleteResult :=
  let c := x.complete
  let empty := Result.mk c.chaining.allocated.val []
  let success := cSuccess host abi (16 * site + 3) c
  let known := if x.knownZero.getLsbD x.qp.val then some false
    else if x.knownOne.getLsbD x.qp.val then some true else none
  if x.kind = .long && decide ((x.cpuid4 &&& (1#64 <<< @LB_SHIFT@#64)) = 0) then
    let raise := cEmitHelper host abi (16 * site + 4)
      (.raiseException @ILLEGAL@ c.sourceIp x.raw (x.slot.zeroExtend 32))
    ⟨true, {empty with code := moveIR .ip (.literal c.sourceIp) ++ raise.map GenericIR.generic}⟩
  else if known = some false then ⟨false, {empty with code := success}⟩
  else
    let skip := x.qp.val != 0 && !known.getD false
    let gate := if skip then [.brcondI64 false (.pr x.qp) 0 6] else []
    let context := { c with hasSkip := skip }
    let result := match x.kind with
      | .indirect r => cIndirect host abi site context r
      | _ => cCompleteDirect host abi site context
    let fallthrough := if result.noReturn then [] else [.setLabel 6] ++ success
    { result with exit := { result.exit with code := gate ++ result.exit.code ++ fallthrough } }

def core (abi : Abi) (site : Nat) (x : PrepareInputs) : CompleteResult :=
  let c := x.complete
  let empty := Result.mk c.chaining.allocated.val []
  if x.kind = .long && !x.cpuid4.getLsbD 0 then
    let raise := emitHelper abi (16 * site + 4)
      (.raiseException 2 c.sourceIp x.raw (x.slot.zeroExtend 32))
    ⟨true, {empty with code := .movI64 .ip (.literal c.sourceIp) :: raise.map GenericIR.generic}⟩
  else if x.knownZero.getLsbD x.qp.val then
    ⟨false, {empty with code := success abi (16 * site + 3) c}⟩
  else
    let skip := x.qp.val != 0 && !x.knownOne.getLsbD x.qp.val
    let context := { c with hasSkip := skip }
    let result := match x.kind with
      | .indirect r => indirect abi site context r
      | _ => completeDirect abi site context
    let code := .brcondI64 false (.pr x.qp) 0 6 :: result.exit.code ++
      (.setLabel 6 :: success abi (16 * site + 3) c)
    if skip then ⟨false, {result.exit with code := code}⟩ else result

theorem corePublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : PrepareInputs) : cCore host abi site x = core abi site x := by
  have lb (features : Word) : decide ((features &&& (1#64 <<< 0#64)) = 0) =
      !features.getLsbD 0 := by bv_decide
  cases kind : x.kind <;> cases z : x.knownZero.getLsbD x.qp.val <;>
    cases o : x.knownOne.getLsbD x.qp.val <;>
    simp only [cCore, core, lb, z, o, kind, directGeneratorPublication,
      indirectGeneratorPublication, helperPublication, successPublication] <;>
    cases feat : x.cpuid4.getLsbD 0 <;> (try simp only [feat]) <;>
    cases qualify : (x.qp.val != 0) <;>
    simp [qualify, moveIR, completeDirect, indirect, List.append_assoc]

end IA64Branch.ChainEmission
