/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

open IA64GenericTail (Abi Operation Ref)
open IA64HelperEmitters (Host)

inductive LeaInstructionOp where
  | call (op : Operation)
  | data (op : LeaOp)
  | materializeCC (value : BitVec 32)
  | eip (op : LeaEipOp)
  deriving DecidableEq

def cLeaAdmittedTrace (host : Host) (abi : Abi) (site : Nat) (next : Ref)
    (ccDirty : Bool) (cc : BitVec 32) (ops : List LeaOp) (eip : List LeaEipOp) : List LeaInstructionOp :=
  let request (offset : Nat) (kind : MovRequest) :=
    (cPublishMovHelper host abi (site + offset) kind next).map LeaInstructionOp.call
  request 0 .ensureExclusive ++ request 1 .codeFetch ++ request 2 .disabledFp ++
    ops.map .data ++ (if ccDirty then [.materializeCC cc] else []) ++ eip.map .eip ++ request 3 .complete

def leaAdmittedTraceSpec (abi : Abi) (site : Nat) (next : Ref)
    (ccDirty : Bool) (cc : BitVec 32) (ops : List LeaOp) (eip : List LeaEipOp) : List LeaInstructionOp :=
  (expectedMovHelper abi (site + 0) .ensureExclusive next).map .call ++
    (expectedMovHelper abi (site + 1) .codeFetch next).map .call ++
    (expectedMovHelper abi (site + 2) .disabledFp next).map .call ++ ops.map .data ++
    (if ccDirty then [.materializeCC cc] else []) ++ eip.map .eip ++
    (expectedMovHelper abi (site + 3) .complete next).map .call

theorem leaAdmittedPublication (host : Host) (abi : Abi) (site : Nat) (next : Ref)
    (ccDirty : Bool) (cc : BitVec 32) (ops : List LeaOp) (eip : List LeaEipOp) :
    cLeaAdmittedTrace host abi site next ccDirty cc ops eip =
      leaAdmittedTraceSpec abi site next ccDirty cc ops eip := by
  simp only [cLeaAdmittedTrace, leaAdmittedTraceSpec, movHelper_matches]

structure LeaPublished where
  next : Ref
  instruction : List LeaInstructionOp
  tbStop : List Operation

def cLeaPublished (host : Host) (abi : Abi) (site : Nat) (location : FlagContext)
    (tb : LeaTBContext) (publication : LeaExitPublication) (cpuEip temporary : Ref)
    (ccDirty : Bool) (cc : BitVec 32) (hasExtract : Nat → Bool) (form : BitVec 16)
    (address32 : Bool) (parts nextPc : BitVec 64) : Option LeaPublished :=
  (cLeaDataOps hasExtract form address32 parts).map fun data =>
    let (next, materialize) := cLeaCompletionArgument location cpuEip temporary nextPc
    ⟨next, cLeaAdmittedTrace host abi site next ccDirty cc data materialize,
      cLeaExitRequest host abi (site + 4) location tb publication (cIa32Step host abi (site + 4))⟩

def leaPublishedSpec (abi : Abi) (site : Nat) (location : FlagContext)
    (tb : LeaTBContext) (publication : LeaExitPublication) (cpuEip temporary : Ref)
    (ccDirty : Bool) (cc : BitVec 32) (hasExtract : Nat → Bool) (form : BitVec 16)
    (address32 : Bool) (parts nextPc : BitVec 64) : Option LeaPublished :=
  (cLeaDataOps hasExtract form address32 parts).map fun data =>
    let (next, materialize) := cLeaCompletionArgument location cpuEip temporary nextPc
    ⟨next, leaAdmittedTraceSpec abi site next ccDirty cc data materialize,
      leaExitRequestSpec abi (site + 4) location tb publication⟩

theorem leaPublished_matches (host : Host) (abi : Abi) (site : Nat) (location : FlagContext)
    (tb : LeaTBContext) (publication : LeaExitPublication) (cpuEip temporary : Ref)
    (ccDirty : Bool) (cc : BitVec 32) (hasExtract : Nat → Bool) (form : BitVec 16)
    (address32 : Bool) (parts nextPc : BitVec 64) :
    cLeaPublished host abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc =
    leaPublishedSpec abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc := by
  simp only [cLeaPublished, leaPublishedSpec, leaAdmittedPublication, leaExitRequest_matches]

theorem leaRegisterResultAndFullPublication :
(((((∀ (code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8)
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
      leaRetireSpec location tb prefixes modrm sib displacement flags position psr breakpoints gprs)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (location : FlagContext)
    (tb : LeaTBContext) (publication : LeaExitPublication) (cpuEip temporary : IA64GenericTail.Ref)
    (ccDirty : Bool) (cc : BitVec 32) (hasExtract : Nat → Bool) (form : BitVec 16)
    (address32 : Bool) (parts nextPc : BitVec 64),
    cLeaPublished host abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc =
    leaPublishedSpec abi site location tb publication cpuEip temporary ccDirty cc
      hasExtract form address32 parts nextPc) ∧
(∀ (location : FlagContext) (cpuEip temporary : IA64GenericTail.Ref) (nextPc : BitVec 64),
    evalLeaCompletionArgument location cpuEip temporary nextPc =
      if location.savedPc = -1 then location.storedEip.setWidth 32
      else if location.pcRelative then (cRelativeEip nextPc location.savedPc location.storedEip).setWidth 32
      else cAbsoluteEip nextPc location.csBase) :=
  ⟨leaRegisterResultAndLifecycle, leaPublished_matches, leaCompletionArgument_matches⟩

end IA64.IA32Logic
