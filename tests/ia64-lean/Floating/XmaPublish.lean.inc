/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64XmaPublication

open IA64GenericTail (Abi Operation)

private def xmaDeclaration : IA64HelperEmitters.Declaration :=
  ⟨"xma", .noResult, [.env, .i32, .i32, .i32, .i32, .i32], 0⟩

private theorem xmaWrapper_match (host : IA64HelperEmitters.Host) :
    IA64HelperEmitters.compiled_xma host = IA64HelperEmitters.expected xmaDeclaration := by
  cases host <;> decide

private def cEmitXma (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (target addend a b : BitVec 7) (mode : Nat) : List Operation :=
  let header := IA64HelperEmitters.compiled_xma host
  let handles := [IA64GenericTail.Ref.env, .i32 (target.zeroExtend 32), .i32 (addend.zeroExtend 32),
    .i32 (a.zeroExtend 32), .i32 (b.zeroExtend 32), .i32 (BitVec.ofNat 32 mode)]
  let resolve := fun operand : IA64HelperEmitters.Operand =>
    IA64GenericTail.Operand.mk operand.conversion (handles[operand.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (header.result.map resolve).toList
    (header.inputs.map resolve) header.metadata

private def expectedEmitXma (abi : Abi) (site : Nat) (target addend a b : BitVec 7) (mode : Nat) :
    List Operation :=
  let reg (r : BitVec 7) : IA64GenericTail.Operand := ⟨.i32, .i32 (r.zeroExtend 32)⟩
  IA64GenericTail.appendCall abi site []
    [⟨.ptr, .env⟩, reg target, reg addend, reg a, reg b, ⟨.i32, .i32 (BitVec.ofNat 32 mode)⟩]
    (IA64HelperEmitters.expectedMetadata xmaDeclaration)

private theorem xmaCall_match (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (target addend a b : BitVec 7) (mode : Nat) :
    cEmitXma host abi site target addend a b mode = expectedEmitXma abi site target addend a b mode := by
  simp only [cEmitXma, xmaWrapper_match, expectedEmitXma, IA64GenericTail.callPublication]
  rfl

inductive Published where
  | scalar (op : IA64FpBitwise.IR)
  | wide (op : Op)
  | highProduct (op : Operation)
  | xmaCall (op : Operation)
  | brcondZeroFast (test : Nat)
  | jumpDone
  | fast
  | done

private def publishOne (primitive : Nat → IA64FpBitwise.Primitive → List IA64FpBitwise.IR)
    (highCall : Nat → Bool → Ref → Ref → Ref → List Operation)
    (xmaCall : Nat → BitVec 7 → BitVec 7 → BitVec 7 → BitVec 7 → Nat → List Operation)
    (site : Nat) : RawOp → List Published
  | .readTags temp row mask =>
    (primitive site (.andi (.scratch temp) (.tag .sig row) mask)).map .scalar
  | .addKnownTags temp mask => (primitive site (.ori (.scratch temp) (.scratch temp) mask)).map .scalar
  | .missingBits dst value known flags =>
    let arg := (value.map IA64FpBitwise.Value.scratch).getD (.literal known)
    (primitive site (.xori (.scratch dst) arg flags)).map .scalar
  | .combineMissing a b => (primitive site (.or (.scratch a) (.scratch a) (.scratch b))).map .scalar
  | .branchFast test => [.brcondZeroFast test]
  | .helper target addend a b mode => (xmaCall site target addend a b mode).map .xmaCall
  | .jumpDone => [.jumpDone]
  | .fast => [.fast]
  | .wide (.highHelper sign dest a b) => (highCall site sign dest a b).map .highProduct
  | .wide op => [.wide op]
  | .tagWrite op => (primitive site op).map .scalar
  | .done => [.done]

def publishBody (primitive : Nat → IA64FpBitwise.Primitive → List IA64FpBitwise.IR)
    (highCall : Nat → Bool → Ref → Ref → Ref → List Operation)
    (xmaCall : Nat → BitVec 7 → BitVec 7 → BitVec 7 → BitVec 7 → Nat → List Operation)
    (site : Nat) (steps : List RawOp) : List Published :=
  steps.zipIdx.flatMap fun (entry, index) => publishOne primitive highCall xmaCall (site + index) entry

def cPublished (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (tcg : IA64FpBitwise.Capabilities) (wide : Capabilities) (cache : Cache) (op : Opcode)
    (i : Registers) : List Published :=
  publishBody (IA64FpBitwise.cPrimitive tcg) (cPublishHigh host abi) (cEmitXma host abi) site (cBody cache wide op i)

def expectedPublished (abi : Abi) (site : Nat)
    (tcg : IA64FpBitwise.Capabilities) (wide : Capabilities) (cache : Cache) (op : Opcode)
    (i : Registers) : List Published :=
  publishBody (IA64FpBitwise.expectedPrimitive tcg) (fun _ => expectedPublishHigh) (expectedEmitXma abi) site
    (expectedBody cache wide op i)

theorem bodyPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (tcg : IA64FpBitwise.Capabilities) (wide : Capabilities) (cache : Cache) (op : Opcode)
    (i : Registers) :
    cPublished host abi site tcg wide cache op i = expectedPublished abi site tcg wide cache op i := by
  have primitive : IA64FpBitwise.cPrimitive tcg = IA64FpBitwise.expectedPrimitive tcg :=
    funext fun n => funext (IA64FpBitwise.primitive_matches tcg n)
  have high : cPublishHigh host abi = fun _ => expectedPublishHigh := by
    funext n sign dest a b
    exact highPublication host abi n sign dest a b
  have xma : cEmitXma host abi = expectedEmitXma abi := by
    funext n target addend a b mode
    exact xmaCall_match host abi n target addend a b mode
  simp only [cPublished, expectedPublished, body_matches, primitive, high, xma]

end IA64XmaPublication
