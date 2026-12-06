/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpBitwise

open IA64GenericTail

private def wrapper (host : IA64HelperEmitters.Host) : Fallback → IA64HelperEmitters.Wrapper
  | .flogical_and => IA64HelperEmitters.compiled_flogical_and host
  | .flogical_andcm => IA64HelperEmitters.compiled_flogical_andcm host
  | .flogical_or => IA64HelperEmitters.compiled_flogical_or host
  | .flogical_xor => IA64HelperEmitters.compiled_flogical_xor host
  | .fswap => IA64HelperEmitters.compiled_fswap host
  | .fmix => IA64HelperEmitters.compiled_fmix host
  | .fsxt => IA64HelperEmitters.compiled_fsxt host
  | .fpmerge => IA64HelperEmitters.compiled_fpmerge host
  | .fmerge_ns => IA64HelperEmitters.compiled_fmerge_ns host
  | .fmerge_s => IA64HelperEmitters.compiled_fmerge_s host
  | .fmerge_se => IA64HelperEmitters.compiled_fmerge_se host
  | .fpabs => IA64HelperEmitters.compiled_fpabs host
  | .fpneg => IA64HelperEmitters.compiled_fpneg host
  | .fpnegabs => IA64HelperEmitters.compiled_fpnegabs host

private def name : Fallback → String
  | .flogical_and => "flogical_and"
  | .flogical_andcm => "flogical_andcm"
  | .flogical_or => "flogical_or"
  | .flogical_xor => "flogical_xor"
  | .fswap => "fswap"
  | .fmix => "fmix"
  | .fsxt => "fsxt"
  | .fpmerge => "fpmerge"
  | .fmerge_ns => "fmerge_ns"
  | .fmerge_s => "fmerge_s"
  | .fmerge_se => "fmerge_se"
  | .fpabs => "fpabs"
  | .fpneg => "fpneg"
  | .fpnegabs => "fpnegabs"

private def formArgument : Fallback → Bool
  | .flogical_and | .flogical_andcm | .flogical_or | .flogical_xor => false
  | .fmerge_ns | .fmerge_s | .fmerge_se | .fpabs | .fpneg | .fpnegabs => false
  | _ => true

private def secondArgument : Fallback → Bool
  | .fpabs | .fpneg | .fpnegabs => false
  | _ => true

private def declared (helper : Fallback) : IA64HelperEmitters.Declaration :=
  ⟨name helper, .noResult,
    [.env, .i32, .i32] ++ (if secondArgument helper then [.i32] else []) ++
      (if formArgument helper then [.i32] else []), 0⟩

private theorem wrapper_matches (host : IA64HelperEmitters.Host) (helper : Fallback) :
    wrapper host helper = IA64HelperEmitters.expected (declared helper) := by
  cases host <;> cases helper <;> decide

private def cEmitFallback (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (helper : Fallback) (i : Sources) (form : BitVec 32) : List Operation :=
  let c := wrapper host helper
  let temp : List Ref := [.env, .i32 (i.destination.zeroExtend 32),
    .i32 (i.first.zeroExtend 32), .i32 (i.second.zeroExtend 32), .i32 form]
  let resolve := fun op : IA64HelperEmitters.Operand =>
    Operand.mk op.conversion (temp[op.parameter]?.getD .env)
  cAppendCall abi site (c.result.map resolve).toList (c.inputs.map resolve) c.metadata

private def expectedEmitFallback (abi : Abi) (site : Nat) (helper : Fallback) (i : Sources)
    (form : BitVec 32) : List Operation :=
  let reg (idx : Register) : Operand := ⟨.i32, .i32 (idx.zeroExtend 32)⟩
  let fixed := [⟨.ptr, .env⟩, reg i.destination, reg i.first] ++
    (if secondArgument helper then [reg i.second] else [])
  let actual := if formArgument helper then fixed ++ [⟨.i32, .i32 form⟩] else fixed
  appendCall abi site [] actual (IA64HelperEmitters.expectedMetadata (declared helper))

private theorem emitFallback_matches (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (helper : Fallback) (i : Sources) (form : BitVec 32) :
    cEmitFallback host abi site helper i form = expectedEmitFallback abi site helper i form := by
  simp only [cEmitFallback, expectedEmitFallback, wrapper_matches, callPublication]
  cases helper <;> rfl

inductive Published where
  | value (op : IR)
  | branchSlow (test : IA64Alu.ValueArgument)
  | branchSlowEq (test : IA64Alu.ValueArgument) (matchValue : Word)
  | jumpDone
  | slow
  | call (op : Operation)
  | done
  deriving DecidableEq

private def publishOne (lower : Nat → Primitive → List IR)
    (fallback : Nat → Fallback → Sources → BitVec 32 → List Operation) (site : Nat) : Step → List Published
  | .value op => (lower site op).map .value
  | .branchSlow test => [.branchSlow (arg test)]
  | .branchSlowEq test value => [.branchSlowEq (arg test) value]
  | .jumpDone => [.jumpDone]
  | .slow => [.slow]
  | .fallback h i form => (fallback site h i form).map .call
  | .done => [.done]

private def publishBody (lower : Nat → Primitive → List IR)
    (fallback : Nat → Fallback → Sources → BitVec 32 → List Operation) (steps : List Step) :
    List Published :=
  steps.zipIdx.flatMap fun (step, index) => publishOne lower fallback index step

def cPublishedBody (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (caps : Capabilities)
    (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) : List Published :=
  publishBody (cPrimitive caps) (fun n => cEmitFallback host abi (site + n))
    (cBody cache op i reverse)

def expectedPublishedBody (abi : Abi) (site : Nat) (caps : Capabilities) (cache : Cache)
    (op : Opcode) (i : Sources) (reverse : Bool) : List Published :=
  publishBody (expectedPrimitive caps) (fun n => expectedEmitFallback abi (site + n))
    (expectedBody cache op i reverse)

theorem bodyPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (caps : Capabilities)
    (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) :
    cPublishedBody host abi site caps cache op i reverse = expectedPublishedBody abi site caps cache op i reverse := by
  have primitive : cPrimitive caps = expectedPrimitive caps :=
    funext (fun n => funext (primitive_matches caps n))
  have helper : cEmitFallback host abi = expectedEmitFallback abi := by
    funext n h args form
    exact emitFallback_matches host abi n h args form
  simp only [cPublishedBody, expectedPublishedBody, body_matches, primitive, helper]

end IA64FpBitwise
