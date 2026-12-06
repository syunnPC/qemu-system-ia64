/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

open IA64GenericTail (Abi ExitOptions Operation Ref)
open IA64HelperEmitters (Declaration Host)

private def ia32StepDeclaration : Declaration :=
  ⟨"single_step", .noReturn, [.env], 2⟩

def cIa32Step (host : Host) (abi : Abi) (site : Nat) : List Operation :=
  let wrapper := IA64HelperEmitters.compiledIa32SingleStep host
  let bind (operand : IA64HelperEmitters.Operand) : IA64GenericTail.Operand :=
    ⟨operand.conversion, .env⟩
  IA64GenericTail.cAppendCall abi site (wrapper.result.map bind).toList
    (wrapper.inputs.map bind) wrapper.metadata

def ia32StepSpec (abi : Abi) (site : Nat) : List Operation :=
  IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩]
    (IA64HelperEmitters.expectedMetadata ia32StepDeclaration)

theorem ia32StepPublication (host : Host) (abi : Abi) (site : Nat) :
    cIa32Step host abi site = ia32StepSpec abi site := by
  rw [cIa32Step, IA64GenericTail.callPublication]
  cases host <;> rfl

structure LeaExitPublication where
  options : ExitOptions
  noGotoTb : Bool
  destinationPage : Bool
  tbWritable : BitVec 64
  splitWxDiff : BitVec 64

def cLeaExitRequest (host : Host) (abi : Abi) (site : Nat) (location : FlagContext)
    (context : LeaTBContext) (publish : LeaExitPublication)
    (usesSingleStep : List Operation) : List Operation :=
  let stop := cLeaTBEnd context.flags (if context.samePage then 1 else 0)
    (if context.opBufferFull then 1 else 0) (if context.exhausted then 1 else 0)
  let canChain := context.directJumps && (!location.pcRelative || context.samePage)
  let trap := context.flags.getLsbD 8
  let irq := context.flags.getLsbD 3
  if stop = 0 then []
  else if stop = 2 && canChain && !publish.noGotoTb && publish.destinationPage then
    IA64GenericTail.cDirect abi publish.options publish.tbWritable publish.splitWxDiff ⟨0, by decide⟩
  else if trap then usesSingleStep
  else if stop = 2 && context.directJumps && !irq then
    IA64GenericTail.cLookup host abi site publish.options
  else IA64GenericTail.cExit0

def leaExitRequestSpec (abi : Abi) (site : Nat) (location : FlagContext)
    (context : LeaTBContext) (publish : LeaExitPublication) : List Operation :=
  if context.flags.getLsbD 8 then ia32StepSpec abi site
  else if context.flags.getLsbD 3 then [.exitTb 0]
  else if context.samePage && !context.opBufferFull && !context.exhausted then []
  else if context.directJumps && (!location.pcRelative || context.samePage) &&
      !publish.noGotoTb && publish.destinationPage then
    IA64GenericTail.direct abi publish.options publish.tbWritable publish.splitWxDiff ⟨0, by decide⟩
  else if context.directJumps then
    IA64GenericTail.exit abi site {publish.options with irqDeferred := false}
  else [.exitTb 0]

theorem leaExitRequest_matches (host : Host) (abi : Abi) (site : Nat) (location : FlagContext)
    (context : LeaTBContext) (publish : LeaExitPublication) :
    cLeaExitRequest host abi site location context publish (cIa32Step host abi site) =
      leaExitRequestSpec abi site location context publish := by
  have lookup : IA64GenericTail.cLookup host abi site publish.options =
      IA64GenericTail.exit abi site {publish.options with irqDeferred := false} := by
    have h := IA64GenericTail.exitPublication host abi site {publish.options with irqDeferred := false}
    simpa [IA64GenericTail.cExit, IA64GenericTail.cLookup, IA64GenericTail.cExit0] using h
  simp only [cLeaExitRequest, leaTBEnd_matches, leaTBEndSpec, leaExitRequestSpec,
    ia32StepPublication, IA64GenericTail.directPublication, IA64GenericTail.cExit0, lookup]
  cases tf : context.flags.getLsbD 8 <;> cases irq : context.flags.getLsbD 3 <;>
    cases page : context.samePage <;> cases full : context.opBufferFull <;>
    cases exhausted : context.exhausted <;> cases jump : context.directJumps <;>
    simp [tf, irq, page, full, exhausted, jump]

end IA64.IA32Logic

namespace IA64.IA32Logic

open IA64GenericTail (Ref)

inductive LeaEipOp where
  | mov (dest source : Ref)
  | add (dest source : Ref) (value : BitVec 64)
  deriving DecidableEq

def cLeaCompletionArgument (location : FlagContext) (cpuEip temporary : Ref)
    (nextPc : BitVec 64) : Ref × List LeaEipOp :=
  if location.savedPc = -1 then (cpuEip, [])
  else if location.pcRelative then
    let delta := nextPc - location.savedPc
    (temporary,
      if delta = 0 then (if temporary = cpuEip then [] else [.mov temporary cpuEip])
      else [.add temporary cpuEip delta])
  else (.i64 ((cAbsoluteEip nextPc location.csBase).zeroExtend 64), [])

def evalLeaCompletionArgument (location : FlagContext) (cpuEip temporary : Ref)
    (nextPc : BitVec 64) : BitVec 32 :=
  let (_, ops) := cLeaCompletionArgument location cpuEip temporary nextPc
  if location.savedPc = -1 then location.storedEip.setWidth 32
  else if !location.pcRelative then cAbsoluteEip nextPc location.csBase
  else match ops with
    | [.add _ _ delta] => (location.storedEip + delta).setWidth 32
    | _ => location.storedEip.setWidth 32

theorem leaCompletionArgument_matches (location : FlagContext) (cpuEip temporary : Ref)
    (nextPc : BitVec 64) :
    evalLeaCompletionArgument location cpuEip temporary nextPc =
      if location.savedPc = -1 then location.storedEip.setWidth 32
      else if location.pcRelative then (cRelativeEip nextPc location.savedPc location.storedEip).setWidth 32
      else cAbsoluteEip nextPc location.csBase := by
  unfold evalLeaCompletionArgument cLeaCompletionArgument
  by_cases saved : location.savedPc = -1
  · simp [saved]
  cases relative : location.pcRelative
  · simp [saved, relative]
  · simp only [saved, if_false, relative, if_true, Bool.not_true, Bool.false_eq_true]
    unfold cRelativeEip
    by_cases zero : nextPc - location.savedPc = 0#64
    · by_cases alias : temporary = cpuEip <;> simp [zero, alias]
    · simp [zero]

end IA64.IA32Logic

namespace IA64.IA32Logic

open IA64GenericTail (Abi Operation Ref)
open IA64HelperEmitters (Host Metadata)

inductive LeaFaultOperation where
  | generic (op : Operation)
  | signedExtend32 (dest source : Ref)
  deriving DecidableEq

private def leaGpMetadata : Metadata :=
  ⟨"helper_info_ia32_raise_exception", "helper_ia32_raise_exception",
    "void (CPUArchState *, int) __attribute__((noreturn))", "ia32_raise_exception", 240, 10⟩

def leaSignExceptionOperand (site : Nat) : Operation → LeaFaultOperation
  | .extuI32I64 dest source =>
    if dest = .extended site 1 then .signedExtend32 dest source
    else .generic (.extuI32I64 dest source)
  | op => .generic op

def cLeaGP (host : Host) (abi : Abi) (site : Nat) : List LeaFaultOperation :=
  let compiled := IA64HelperEmitters.compiledIa32RaiseException host
  let bind (op : IA64HelperEmitters.Operand) : IA64GenericTail.Operand :=
    ⟨op.conversion, if op.parameter = 0 then .env else .i32 13⟩
  (IA64GenericTail.cAppendCall abi site (compiled.result.map bind).toList
    (compiled.inputs.map bind) compiled.metadata).map (leaSignExceptionOperand site)

def leaGPSpec (abi : Abi) (site : Nat) : List LeaFaultOperation :=
  let extend := abi.i32Layout == .extendUnsigned
  let extendPointer := extend && !abi.pointer64
  let environment : IA64GenericTail.Operand :=
    if extendPointer then ⟨.i64, .extended site 0⟩ else ⟨.ptr, .env⟩
  let exception : IA64GenericTail.Operand :=
    if extend then ⟨.i64, .extended site 1⟩ else ⟨.i32, .i32 13⟩
  (if extendPointer then [.generic (.extuI32I64 (.extended site 0) .env)] else []) ++
  (if extend then [.signedExtend32 (.extended site 1) (.i32 13)] else []) ++
    [.generic (.call [] [environment, exception] leaGpMetadata)]

theorem leaGP_matches (host : Host) (abi : Abi) (site : Nat) :
    cLeaGP host abi site = leaGPSpec abi site := by
  rw [cLeaGP, IA64GenericTail.callPublication]
  rcases abi with ⟨pointer64, layout, even⟩
  cases host <;> cases pointer64 <;> cases layout <;>
    simp [leaGPSpec, leaGpMetadata, IA64HelperEmitters.compiledIa32RaiseException,
      IA64GenericTail.appendCall, IA64GenericTail.needsExtension, IA64GenericTail.usesI32,
      leaSignExceptionOperand]


end IA64.IA32Logic
