/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64SetfPublication

open IA64Alu
open IA64FpBitwise (Cache Register Value Primitive)
open IA64GenericTail (Abi Operation)

structure Capabilities where
  scalar : IA64FpBitwise.Capabilities
  extractSign : Bool
  extractHalf : Bool
  andOne : Bool

inductive Published where
  | fp (op : IA64FpBitwise.IR)
  | value (op : IrValueInsn)
  | branchI64 (cond : ValueCond) (test : ValueArgument) (imm : BitVec 64) (label : Label)
  | call (op : Operation)
  | jump (label : Label)
  | label (label : Label)

private def extractOp (dst src : Value) (ofs len : Nat) : Published :=
  .value ⟨.extract, [IA64FpBitwise.arg dst, IA64FpBitwise.arg src,
    .immediate (BitVec.ofNat 64 ofs), .immediate (BitVec.ofNat 64 len)]⟩

private def cExtractSign (caps : Capabilities) (dst src : Value) : List Published :=
  let lower := IA64FpBitwise.cPrimitive caps.scalar 0
  if caps.extractSign then [extractOp dst src 31 1]
  else if caps.extractHalf then [extractOp dst src 0 32] ++ (lower (.shri dst dst 31)).map .fp
  else if caps.andOne then
    ((lower (.shri dst src 31)) ++ lower (.andi dst dst 1)).map .fp
  else
    ((lower (.shli dst src 32)) ++ lower (.shri dst dst 63)).map .fp

private def extractSpec (caps : Capabilities) (dst src : Value) : List Published :=
  let lower := IA64FpBitwise.expectedPrimitive caps.scalar 0
  match caps.extractSign, caps.extractHalf, caps.andOne with
  | true, _, _ => [extractOp dst src 31 1]
  | false, true, _ => extractOp dst src 0 32 :: (lower (.shri dst dst 31)).map .fp
  | false, false, true => (lower (.shri dst src 31)).map .fp ++ (lower (.andi dst dst 1)).map .fp
  | false, false, false => (lower (.shli dst src 32)).map .fp ++ (lower (.shri dst dst 63)).map .fp

private theorem extract_matches (caps : Capabilities) (dst src : Value) :
    cExtractSign caps dst src = extractSpec caps dst src := by
  cases caps with
  | mk scalar full small mask =>
    cases full <;> cases small <;> cases mask <;>
      simp only [cExtractSign, extractSpec, if_true, if_false, Bool.false_eq_true,
        IA64FpBitwise.primitive_matches, List.map_append, List.singleton_append]

private def declaration (single : Bool) : IA64HelperEmitters.Declaration :=
  ⟨if single then "setf_s" else "setf_exp", .noResult, [.env, .i32, .i64], 0⟩

private def wrapper (host : IA64HelperEmitters.Host) (single : Bool) : IA64HelperEmitters.Wrapper :=
  if single then IA64HelperEmitters.compiled_setf_s host else IA64HelperEmitters.compiled_setf_exp host

private theorem wrapper_matches (host : IA64HelperEmitters.Host) (single : Bool) :
    wrapper host single = IA64HelperEmitters.expected (declaration single) := by
  cases host <;> cases single <;> decide

private def helperValue : Value → IA64GenericTail.Ref
  | .gr source => .gr source.toFin
  | .literal value => .i64 value
  | _ => .i64 0

private def cCall (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (single : Bool) (dst : Register) (src : Value) : List Operation :=
  let compiled := wrapper host single
  let operands := [IA64GenericTail.Ref.env, .i32 (dst.zeroExtend 32), helperValue src]
  let bind := fun item : IA64HelperEmitters.Operand =>
    IA64GenericTail.Operand.mk item.conversion (operands[item.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (compiled.result.map bind).toList
    (compiled.inputs.map bind) compiled.metadata

private def callSpec (abi : Abi) (site : Nat) (single : Bool) (dst : Register)
    (src : Value) : List Operation :=
  IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i32, .i32 (dst.zeroExtend 32)⟩,
    ⟨.i64, helperValue src⟩] (IA64HelperEmitters.expectedMetadata (declaration single))

private theorem call_matches (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (single : Bool) (dst : Register) (src : Value) :
    cCall host abi site single dst src = callSpec abi site single dst src := by
  simp only [cCall, callSpec, wrapper_matches, IA64GenericTail.callPublication]
  rfl

private def emit (primitive : Nat → Primitive → List IA64FpBitwise.IR)
    (extract : Value → Value → List Published)
    (scalar : ValueOp × List ValueArgument → List IrValueInsn)
    (call : Nat → Bool → Register → Value → List Operation) (site : Nat) : WriteOp → List Published
  | .fp op => (primitive site op).map .fp
  | .extractSign dst src => extract dst src
  | .addi dst src imm =>
    (scalar (.addi, [IA64FpBitwise.arg dst, IA64FpBitwise.arg src, .immediate imm])).map .value
  | .branchI64 cond test imm label => [.branchI64 cond (IA64FpBitwise.arg test) imm label]
  | .call single dst src => (call site single dst src).map .call
  | .jump label => [.jump label]
  | .label label => [.label label]

def cPublished (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (caps : Capabilities) (cache : Cache) (dst src : Register) (op : Opcode) : List Published :=
  (cBody cache dst src op).zipIdx.flatMap fun (step, index) =>
    emit (IA64FpBitwise.cPrimitive caps.scalar) (cExtractSign caps) (cIrValue caps.scalar.values)
      (cCall host abi) (site + index) step

def expectedPublished (abi : Abi) (site : Nat) (caps : Capabilities) (cache : Cache)
    (dst src : Register) (op : Opcode) : List Published :=
  (bodySpec cache dst src op).zipIdx.flatMap fun (step, index) =>
    emit (IA64FpBitwise.expectedPrimitive caps.scalar) (extractSpec caps)
      (irValueSpec caps.scalar.values) (callSpec abi) (site + index) step

theorem bodyPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (caps : Capabilities) (cache : Cache) (dst src : Register) (op : Opcode) :
    cPublished host abi site caps cache dst src op = expectedPublished abi site caps cache dst src op := by
  have fp := funext fun n => funext (IA64FpBitwise.primitive_matches caps.scalar n)
  have ex := funext fun d => funext (extract_matches caps d)
  have scalar := funext (irValue_match caps.scalar.values)
  have helper := funext fun n => funext fun single => funext fun d => funext (call_matches host abi n single d)
  simp only [cPublished, expectedPublished, body_matches, fp, ex, scalar, helper]

end IA64SetfPublication
