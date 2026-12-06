/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

open IA64GenericTail (Abi Operation Ref)
open IA64HelperEmitters (Host Declaration Wrapper Operand)

private inductive MovRequest where
  | ensureExclusive | codeFetch | disabledFp | complete

private def declaration : MovRequest → Declaration
  | .ensureExclusive => ⟨"alat_ensure_exclusive", .noResult, [.env], 0⟩
  | .codeFetch => ⟨"ia32_code_fetch_check", .noResult, [.env], 0⟩
  | .disabledFp => ⟨"ia32_check_disabled_fp", .noResult, [.env, .i32], 0⟩
  | .complete => ⟨"ia32_complete_instruction", .noResult, [.env, .targetLong], 0⟩

private def cMovWrapper (host : Host) : MovRequest → Wrapper
  | .ensureExclusive => IA64HelperEmitters.compiled_alat_ensure_exclusive host
  | .codeFetch => IA64HelperEmitters.compiled_ia32_code_fetch_check host
  | .disabledFp => IA64HelperEmitters.compiled_ia32_check_disabled_fp host
  | .complete => IA64HelperEmitters.compiled_ia32_complete_instruction host

private theorem movWrapper_matches (host : Host) (request : MovRequest) :
    cMovWrapper host request = IA64HelperEmitters.expected (declaration request) := by
  cases host <;> cases request <;> decide

private def cPublishMovHelper (host : Host) (abi : Abi) (site : Nat) (request : MovRequest)
    (next : Ref) : List Operation :=
  let header := cMovWrapper host request
  let handles : List Ref :=
    match request with
    | .ensureExclusive | .codeFetch => [.env]
    | .disabledFp => [.env, .i32 0]
    | .complete => [.env, next]
  let bind := fun item : Operand =>
    IA64GenericTail.Operand.mk item.conversion (handles[item.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (header.result.map bind).toList
    (header.inputs.map bind) header.metadata

private def expectedMovHelper (abi : Abi) (site : Nat) (request : MovRequest) (next : Ref) :
    List Operation :=
  let env : IA64GenericTail.Operand := ⟨.ptr, .env⟩
  let params := match request with
    | .ensureExclusive | .codeFetch => [env]
    | .disabledFp => [env, ⟨.i32, .i32 0⟩]
    | .complete => [env, ⟨.i64, next⟩]
  IA64GenericTail.appendCall abi site [] params
    (IA64HelperEmitters.expectedMetadata (declaration request))

private theorem movHelper_matches (host : Host) (abi : Abi) (site : Nat)
    (request : MovRequest) (next : Ref) :
    cPublishMovHelper host abi site request next = expectedMovHelper abi site request next := by
  cases request <;>
    simp only [cPublishMovHelper, expectedMovHelper, movWrapper_matches, IA64GenericTail.callPublication] <;> rfl

/-- Published IA-32 instructions once their sequential, legacy slot is
admitted. The already formed continuation temp is a symbolic shared operand. -/
inductive MovBridgeOp where
  | call (op : Operation)
  | data (op : MovImmediateOp)
  | ccOp (code : BitVec 32)
  deriving DecidableEq

def cMovBridge (host : Host) (abi : Abi) (site : Nat) (next : Ref) (ccDirty : Bool) (cc : BitVec 32)
    (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw : BitVec 8) (immediate : BitVec 32) :
    Option (List MovBridgeOp) :=
  (cMovSequence extract32 code32 prefixes raw immediate).map fun body =>
    let call (offset : Nat) (request : MovRequest) : List MovBridgeOp :=
      (cPublishMovHelper host abi (site + offset) request next).map .call
    call 0 .ensureExclusive ++ call 1 .codeFetch ++ call 2 .disabledFp ++ body.map .data ++
      (if ccDirty then [.ccOp cc] else []) ++ call 3 .complete

def movBridgeSpec (abi : Abi) (site : Nat) (next : Ref) (ccDirty : Bool) (cc : BitVec 32)
    (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw : BitVec 8) (immediate : BitVec 32) :
    Option (List MovBridgeOp) :=
  (movSequenceSpec extract32 code32 prefixes raw immediate).map fun body =>
    (expectedMovHelper abi (site + 0) .ensureExclusive next).map .call ++
      (expectedMovHelper abi (site + 1) .codeFetch next).map .call ++
      (expectedMovHelper abi (site + 2) .disabledFp next).map .call ++ body.map .data ++
      (if ccDirty then [.ccOp cc] else []) ++
      (expectedMovHelper abi (site + 3) .complete next).map .call

theorem movBridgePublication (host : Host) (abi : Abi) (site : Nat) (next : Ref) (ccDirty : Bool)
    (cc : BitVec 32) (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw : BitVec 8)
    (imm : BitVec 32) (legal : flagLegacyPrefixes prefixes) (_sizeFits : prefixes.length + 5 ≤ 15) :
    cMovBridge host abi site next ccDirty cc extract32 code32 prefixes raw imm =
      movBridgeSpec abi site next ccDirty cc extract32 code32 prefixes raw imm := by
  simp only [cMovBridge, movBridgeSpec, movImmediatePublication _ _ _ _ _ legal.1,
    movHelper_matches]

theorem movAcceptedWithBridge :
  ((∀ (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw : BitVec 8) (bytes : BitVec 32),
    flagLegacyPrefixes prefixes → prefixes.length + 5 ≤ 15 →
    cMovSequence extract32 code32 prefixes raw bytes = movSequenceSpec extract32 code32 prefixes raw bytes) ∧
  (∀ (width : BitVec 2) (reg : BitVec 3) (old : BitVec 64) (imm : BitVec 32),
    width < 3 → cRegisterWrite width reg old (cImmediate width imm) =
      writeRegister width reg old (imm.zeroExtend 64))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (next : IA64GenericTail.Ref) (ccDirty : Bool) (cc : BitVec 32) (extract32 code32 : Bool)
    (prefixes : List (BitVec 8)) (raw : BitVec 8) (imm : BitVec 32),
  flagLegacyPrefixes prefixes → prefixes.length + 5 ≤ 15 →
    cMovBridge host abi site next ccDirty cc extract32 code32 prefixes raw imm =
      movBridgeSpec abi site next ccDirty cc extract32 code32 prefixes raw imm) :=
  ⟨movImmediateAccepted, movBridgePublication⟩

theorem movImmediateBridgeWithContinuation :
(((∀ (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw : BitVec 8) (bytes : BitVec 32),
    flagLegacyPrefixes prefixes → prefixes.length + 5 ≤ 15 →
    cMovSequence extract32 code32 prefixes raw bytes = movSequenceSpec extract32 code32 prefixes raw bytes) ∧
  (∀ (width : BitVec 2) (reg : BitVec 3) (old : BitVec 64) (imm : BitVec 32),
    width < 3 → cRegisterWrite width reg old (cImmediate width imm) =
      writeRegister width reg old (imm.zeroExtend 64))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (next : IA64GenericTail.Ref) (ccDirty : Bool) (cc : BitVec 32) (extract32 code32 : Bool)
    (prefixes : List (BitVec 8)) (raw : BitVec 8) (imm : BitVec 32),
  flagLegacyPrefixes prefixes → prefixes.length + 5 ≤ 15 →
    cMovBridge host abi site next ccDirty cc extract32 code32 prefixes raw imm =
      movBridgeSpec abi site next ccDirty cc extract32 code32 prefixes raw imm)) ∧
(∀ (location : FlagContext) (prefixes : List (BitVec 8))
    (width : BitVec 2) (position : BitVec 32), width < 3 →
    location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    cMovContinuation location prefixes width =
      sequentialEipSpec position prefixes (immediateSize width)) :=
  ⟨movAcceptedWithBridge, movContinuation_matches⟩

end IA64.IA32Logic
