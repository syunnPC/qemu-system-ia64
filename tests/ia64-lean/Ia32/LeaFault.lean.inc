/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

-- Vol. 4 p. 4:259 gives #UD for a register source. Vol. 2 pp. 2:220,
-- 2:233 describe the corresponding Instruction Intercept and IIM.
def cLeaFault (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8)
    (displacement : BitVec 32) (bytes : BitVec 64) : Option (BitVec 64 × BitVec 32) :=
  let form := cLeaForm 0x8d modrm (if data32 then 1 else 0) 0
    (if prefixBits.getLsbD 2 then 1 else 0)
  if !form.getLsbD 5 || form.getLsbD 6 then
    let parts := cAddressParts modrm sib displacement (if address32 then 1 else 0)
    let opcodeBytes := (1 + leaOperandBytes parts).setWidth 4
    some (cIllegalIim bytes opcodeBytes,
      cIllegalCode prefixLength (if data32 then 1 else 0) (if address32 then 1 else 0)
        prefixBits segment)
  else none

def leaFaultSpec (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8)
    (bytes : BitVec 64) : Option (BitVec 64 × BitVec 32) :=
  if modrm.extractLsb' 6 2 = 3 ∨ prefixBits.getLsbD 2 = true then
    some (opcodeIim bytes ((1 + leaOperandBytesSpec address32 modrm sib).setWidth 4),
      illegalCode prefixLength data32 address32 prefixBits segment)
  else none

private theorem leaFaultSelect (modrm : BitVec 8) (data32 locked : Bool) :
    (!(leaForm 0x8d modrm data32 false locked).getLsbD 5 ||
       (leaForm 0x8d modrm data32 false locked).getLsbD 6) =
      decide (modrm.extractLsb' 6 2 = 3 ∨ locked = true) := by
  dsimp only [leaForm]
  bv_decide

theorem leaFault_matches (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8)
    (displacement : BitVec 32) (bytes : BitVec 64) (valid : segment.msb = true ∨ segment < 6) :
    cLeaFault data32 address32 prefixLength prefixBits segment modrm sib displacement bytes =
      leaFaultSpec data32 address32 prefixLength prefixBits segment modrm sib bytes := by
  have form := leaForm_matches 0x8d modrm data32 false (prefixBits.getLsbD 2)
  simp only [Bool.false_eq_true, if_false] at form
  simp only [cLeaFault, leaFaultSpec, form, leaFaultSelect, decide_eq_true_eq,
    addressParts_matches, leaOperandBytes_matches, illegalIim_matches,
    illegalCode_matches _ _ _ _ _ valid]

open IA64GenericTail (Abi Operation)
open IA64HelperEmitters (Declaration Host)

private def leaInterceptDeclaration : Declaration :=
  ⟨"ia32_instruction_intercept", .noReturn, [.env, .i64, .i32], 0⟩

def cLeaIntercept (host : Host) (abi : Abi) (site : Nat) (iim : BitVec 64)
    (code : BitVec 32) : List Operation :=
  let compiled := IA64HelperEmitters.compiled_ia32_instruction_intercept host
  let arguments := [IA64GenericTail.Ref.env, .i64 iim, .i32 code]
  let bind (op : IA64HelperEmitters.Operand) : IA64GenericTail.Operand :=
    ⟨op.conversion, arguments[op.parameter]?.getD .env⟩
  IA64GenericTail.cAppendCall abi site (compiled.result.map bind).toList
    (compiled.inputs.map bind) compiled.metadata

def leaInterceptSpec (abi : Abi) (site : Nat) (iim : BitVec 64)
    (code : BitVec 32) : List Operation :=
  IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, .i64 iim⟩, ⟨.i32, .i32 code⟩]
    (IA64HelperEmitters.expectedMetadata leaInterceptDeclaration)

theorem leaInterceptPublication (host : Host) (abi : Abi) (site : Nat) (iim : BitVec 64)
    (code : BitVec 32) :
    cLeaIntercept host abi site iim code = leaInterceptSpec abi site iim code := by
  rw [cLeaIntercept, IA64GenericTail.callPublication]
  cases host <;> rfl

private def validLeaSegment (segment : BitVec 8) : Prop :=
  segment.msb = true ∨ segment < 6

private theorem leaPrefixPreservesSegment (byte flags segment : BitVec 8)
    (valid : validLeaSegment segment) :
    validLeaSegment ((prefixStep byte flags segment).extractLsb' 8 8) := by
  dsimp only [validLeaSegment, prefixStep] at *
  bv_decide

private theorem leaPrefixesPreserveSegment (prefixes : List (BitVec 8)) (state : BitVec 32)
    (valid : validLeaSegment (state.extractLsb' 8 8)) :
    validLeaSegment ((processPrefixes prefixStep prefixes state).extractLsb' 8 8) := by
  induction prefixes generalizing state with
  | nil => exact valid
  | cons head tail ih =>
    exact ih _ (leaPrefixPreservesSegment head (state.extractLsb' 0 8)
      (state.extractLsb' 8 8) valid)

private def leaFetchedWord (address32 : Bool) (modrm sib : BitVec 8)
    (displacement : BitVec 32) : BitVec 64 :=
  let usesSib := address32 && modrm.extractLsb' 6 2 != 3 && modrm.extractLsb' 0 3 == 4
  if usesSib then 0#8 ++ displacement ++ sib ++ modrm ++ 0x8d#8
  else 0#16 ++ displacement ++ modrm ++ 0x8d#8

def cLeaRawFault (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement : BitVec 32) : Option (BitVec 64 × BitVec 32) :=
  let scan := processPrefixes cPrefixStep prefixes 0xff00
  let address32 := code32 != scan.getLsbD 4
  let data32 := code32 != scan.getLsbD 3
  cLeaFault data32 address32 (BitVec.ofNat 5 prefixes.length) (scan.extractLsb' 0 3)
    (scan.extractLsb' 8 8) modrm sib displacement (leaFetchedWord address32 modrm sib displacement)

def leaRawFaultSpec (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement : BitVec 32) : Option (BitVec 64 × BitVec 32) :=
  let scan := processPrefixes prefixStep prefixes 0xff00
  let address32 := code32 != scan.getLsbD 4
  let data32 := code32 != scan.getLsbD 3
  leaFaultSpec data32 address32 (BitVec.ofNat 5 prefixes.length) (scan.extractLsb' 0 3)
    (scan.extractLsb' 8 8) modrm sib (leaFetchedWord address32 modrm sib displacement)

theorem leaRawFault_matches (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement : BitVec 32) :
    cLeaRawFault code32 prefixes modrm sib displacement =
      leaRawFaultSpec code32 prefixes modrm sib displacement := by
  simp only [cLeaRawFault, leaRawFaultSpec, processPrefixes_matches]
  exact leaFault_matches _ _ _ _ _ _ _ _ _
    (leaPrefixesPreserveSegment _ 0xff00 (Or.inl rfl))


theorem leaRegisterResultAndIntercept :
((∀ (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
  (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs) ∧
(∀ (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement position : BitVec 32),
    flagLegacyPrefixes prefixes → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    cLeaContinuation location code32 prefixes modrm sib displacement =
      sequentialEipSpec position prefixes (leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8) (displacement : BitVec 32)
    (bytes : BitVec 64), segment.msb = true ∨ segment < 6 →
    (cLeaFault data32 address32 prefixLength prefixBits segment modrm sib displacement bytes).map
      (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaFaultSpec data32 address32 prefixLength prefixBits segment modrm sib bytes).map
      (fun (iim, code) => leaInterceptSpec abi site iim code)) := by
  refine ⟨leaRegisterResultWithContinuation, ?_⟩
  intro host abi site data32 address32 prefixLength prefixBits segment modrm sib displacement bytes valid
  simp only [leaFault_matches _ _ _ _ _ _ _ _ _ valid, leaInterceptPublication]


theorem leaRegisterResultAndPublication :
(((∀ (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
  (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs) ∧
(∀ (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement position : BitVec 32),
    flagLegacyPrefixes prefixes → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    cLeaContinuation location code32 prefixes modrm sib displacement =
      sequentialEipSpec position prefixes (leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8) (displacement : BitVec 32)
    (bytes : BitVec 64), segment.msb = true ∨ segment < 6 →
    (cLeaFault data32 address32 prefixLength prefixBits segment modrm sib displacement bytes).map
      (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaFaultSpec data32 address32 prefixLength prefixBits segment modrm sib bytes).map
      (fun (iim, code) => leaInterceptSpec abi site iim code))) ∧
(∀ (canExtract : Nat → Bool) (temps : LeaTemps) (form : BitVec 16)
    (address32 : Bool) (parts : BitVec 64),
    form.getLsbD 5 = true → form.getLsbD 6 = false →
    (form.extractLsb' 3 2 = 1 ∨ form.extractLsb' 3 2 = 2) →
    (cLeaDataOps canExtract form address32 parts).map
      (fun seq => (seq.foldl LeaOp.run temps).regs) =
      some fun readReg =>
        let dest := form.extractLsb' 0 3
        let word := effectiveOffsetSpec temps.regs parts
        let narrowed := if address32 then word &&& 0xffffffff else word &&& 0xffff
        if readReg = dest then writeRegister (form.extractLsb' 3 2) dest (temps.regs dest) narrowed
        else temps.regs readReg) ∧
(∀ (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (displacement : BitVec 32),
    cLeaRawFault code32 prefixes modrm sib displacement =
      leaRawFaultSpec code32 prefixes modrm sib displacement) :=
  ⟨leaRegisterResultAndIntercept, leaDataOps_run, leaRawFault_matches⟩

theorem leaRegisterResultAndLifecycle :
((((∀ (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
  (encoded : BitVec 32) (gprs : BitVec 3 → BitVec 64),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cLeaSequence code32 prefixes raw modrm sib encoded gprs =
      leaSequenceSpec code32 prefixes raw modrm sib encoded gprs) ∧
(∀ (location : FlagContext) (code32 : Bool) (prefixes : List (BitVec 8))
    (modrm sib : BitVec 8) (displacement position : BitVec 32),
    flagLegacyPrefixes prefixes → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    cLeaContinuation location code32 prefixes modrm sib displacement =
      sequentialEipSpec position prefixes (leaOperandBytesSpec (code32 != prefixes.contains 0x67) modrm sib))) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (data32 address32 : Bool) (prefixLength : BitVec 5)
    (prefixBits : BitVec 3) (segment modrm sib : BitVec 8) (displacement : BitVec 32)
    (bytes : BitVec 64), segment.msb = true ∨ segment < 6 →
    (cLeaFault data32 address32 prefixLength prefixBits segment modrm sib displacement bytes).map
      (fun (iim, code) => cLeaIntercept host abi site iim code) =
    (leaFaultSpec data32 address32 prefixLength prefixBits segment modrm sib bytes).map
      (fun (iim, code) => leaInterceptSpec abi site iim code))) ∧
(∀ (canExtract : Nat → Bool) (temps : LeaTemps) (form : BitVec 16)
    (address32 : Bool) (parts : BitVec 64),
    form.getLsbD 5 = true → form.getLsbD 6 = false →
    (form.extractLsb' 3 2 = 1 ∨ form.extractLsb' 3 2 = 2) →
    (cLeaDataOps canExtract form address32 parts).map
      (fun seq => (seq.foldl LeaOp.run temps).regs) =
      some fun readReg =>
        let dest := form.extractLsb' 0 3
        let word := effectiveOffsetSpec temps.regs parts
        let narrowed := if address32 then word &&& 0xffffffff else word &&& 0xffff
        if readReg = dest then writeRegister (form.extractLsb' 3 2) dest (temps.regs dest) narrowed
        else temps.regs readReg) ∧
(∀ (code32 : Bool) (prefixes : List (BitVec 8)) (modrm sib : BitVec 8) (displacement : BitVec 32),
    cLeaRawFault code32 prefixes modrm sib displacement =
      leaRawFaultSpec code32 prefixes modrm sib displacement)) ∧
(∀ (location : FlagContext) (tb : LeaTBContext)
    (prefixes : List (BitVec 8)) (modrm sib : BitVec 8)
    (displacement flags position : BitVec 32) (psr : BitVec 64) (breakpoints : BitVec 32)
    (gprs : BitVec 3 → BitVec 64), flagLegacyPrefixes prefixes →
    prefixes.length + 7 ≤ 15 → location.savedPc ≠ -1 →
    position = location.linearPc.setWidth 32 - location.csBase.setWidth 32 →
    (location.pcRelative = true →
      location.storedEip.setWidth 32 = location.savedPc.setWidth 32 - location.csBase.setWidth 32) →
    (location.pcRelative = true → tb.directJumps = true →
      tb.samePage = true → location.code32 = false →
      sequentialEipSpec position prefixes
        (leaOperandBytesSpec (location.code32 != prefixes.contains 0x67) modrm sib) < 0x10000) →
    cLeaRetire location tb prefixes modrm sib displacement flags psr breakpoints gprs =
      leaRetireSpec location tb prefixes modrm sib displacement flags position psr breakpoints gprs) :=
  ⟨leaRegisterResultAndPublication, leaRetire_matches⟩

end IA64.IA32Logic
