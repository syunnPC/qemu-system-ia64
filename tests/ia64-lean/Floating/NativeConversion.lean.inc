/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FpNativeConversion

def SignedPublication : Prop :=
open IA64FpPublication FullDecodeImplementation FullDecodeSpec in
∀ (s : IA64Slot.State) (o : IA64Alu.AluSlotOptions) (f : Cache)
  (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions)
  (site : Nat) (low high ip : BitVec 64) (index : BitVec 2),
  cBundlePublished s o f host abi exit site .FCVT_XF low high ip index =
    expectedBundlePublished s o f abi exit site .FCVT_XF low high ip index ∧
  (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm .FCVT_XF) low high index →
    (cBundlePublished s o f host abi exit site .FCVT_XF low high ip index).isSome = true)

def SignedEffects : Prop :=
open IA64.Floating IA64.Floating.FixedRound in
((∀ (low high ip : BitVec 64) (index : BitVec 2)
  (read : BitVec 7 → Source) (state : FpWriteState),
  f11Encoding low high index →
  let raw := FullDecodeSpec.slotBits low high index
  let dest := raw.extractLsb' 6 7
  let src := raw.extractLsb' 13 7
  canonicalSource (read src) →
  sourceValue (read src) = state.fr src →
  1 < dest →
  let result := cFixedExtendedBundleWrite low high ip index read state
  fixedExtendedResult (state.fr src) (result.fr dest) ∧
  (∀ reg, reg ≠ dest → result.fr reg = state.fr reg) ∧
  result.psr = markFpModified dest state.psr ∧
  result.live = (state.live || decide (32 ≤ dest))) ∧
(∀ (low high ip : BitVec 64) (index : BitVec 2) (context : XmaContext)
  (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word),
  f11Encoding low high index →
  XmaEntryFacts context state →
  let raw := FullDecodeSpec.slotBits low high index
  let dest := raw.extractLsb' 6 7
  let src := raw.extractLsb' 13 7
  (prepareF2 context.predicates state.psr
    (conversionAdmissionRecord dest src (raw.extractLsb' 0 6) raw ip index) = .dispatch →
    canonicalSource (read src) ∧ sourceValue (read src) = state.fr src) →
  xfCommitRefines raw ip index context.predicates state fpsr
    (cXfBundleCommit low high ip index context read state fpsr))) ∧
(∀ (low high ip : BitVec 64) (index : BitVec 2)
  (read : BitVec 7 → Source) (predicates : Predicates) (state : FpWriteState) (fpsr : Word)
  (before : IA64Slot.State) (va pa : Bool) (committed : Committed) (executed : Bool),
  f11Encoding low high index →
  before.ip = ip → state.psr = before.psr →
  IA64Slot.SDM.ri before.psr = index.setWidth 64 →
  before.psr.getLsbD 34 = false → before.psr &&& (0x28e000000000 : Word) = 0 →
  IA64Slot.SDM.instructionDebug before.psr = false → before.psr.getLsbD 40 = false →
  (if before.psr.getLsbD 36 then va else pa) = true →
  let raw := FullDecodeSpec.slotBits low high index
  let dest := raw.extractLsb' 6 7
  let src := raw.extractLsb' 13 7
  let slot := conversionSlot index
  (prepareF2 predicates state.psr
    (conversionAdmissionRecord dest src (raw.extractLsb' 0 6) raw ip index) = .dispatch →
    canonicalSource (read src) ∧ sourceValue (read src) = state.fr src) →
  cXfBundleCommit low high ip index (cConversionEntry predicates) read state fpsr =
    .normal committed executed →
  committed.2 = fpsr ∧
  cFinishConversion
    (some (cXfBundleCommit low high ip index (cConversionEntry predicates) read state fpsr))
    before ip slot va pa =
    some (sdmFinishedConversion before ip slot committed executed))

-- Intel SDM Vol. 3 p. 3:72: a single F11 form with exact signed
-- conversion. The publication includes all dispatch and exit paths.
def SignedFamily : Prop :=
  (∃ low high index, IA64.Floating.f11Encoding low high index) ∧
  SignedPublication ∧ SignedEffects

theorem signedFamily : SignedFamily := by
  refine ⟨⟨0x182000000000000c#64, 0x3800#64, 1, ?_⟩,
    IA64FpPublication.publish_FCVT_XF, IA64.Floating.FixedRound.f11ConversionPaths⟩
  unfold IA64.Floating.f11Encoding FullDecodeSpec.aBundleEncoding FullDecodeSpec.formUnit
    FullDecodeSpec.aEncoding
  decide

end IA64FpNativeConversion

namespace IA64FpNativeConversion
open IA64.Floating IA64.Floating.FixedRound

def toIntegerOpcode (unsigned : Bool) : IA64FpPublication.Opcode :=
  if unsigned then .FCVT_FXU else .FCVT_FX

def ToIntegerPublication : Prop :=
  open IA64FpPublication in
  ∀ (unsigned : Bool) (s : IA64Slot.State) (o : IA64Alu.AluSlotOptions) (f : Cache)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions)
    (site : Nat) (low high ip : Word) (index : BitVec 2),
    cBundlePublished s o f host abi exit site (toIntegerOpcode unsigned) low high ip index =
      expectedBundlePublished s o f abi exit site (toIntegerOpcode unsigned) low high ip index ∧
    (f10Encoding unsigned low high index →
      (cBundlePublished s o f host abi exit site (toIntegerOpcode unsigned) low high ip index).isSome = true)

def ToIntegerEffects : Prop :=
  ∀ (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (context : XmaContext) (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word),
    f10Encoding unsigned low high index → XmaEntryFacts context state → fpsr.getLsbD 12 = false →
    let raw := FullDecodeSpec.slotBits low high index
    let op := fxOperands raw
    (prepareF2 context.predicates state.psr (fxAdmissionRecord op raw ip index) = .dispatch →
      canonicalSource (read op.src) ∧ sourceValue (read op.src) = state.fr op.src) →
    cFxBundleTransaction unsigned low high ip index context read state fpsr =
      sdmFxBundleTransaction unsigned low high ip index context.predicates state fpsr

-- Intel SDM Vol. 3 pp. 3:70–71, F10. Bits 27 and 28 designate
-- signed/unsigned and FPSR-controlled/truncating forms respectively.
def ToIntegerFamily : Prop :=
  (∀ unsigned truncate : Bool, ∃ low high index,
    f10Encoding unsigned low high index ∧
    (FullDecodeSpec.slotBits low high index).getLsbD 28 = truncate) ∧
  ToIntegerPublication ∧ ToIntegerEffects

theorem toIntegerFamily : ToIntegerFamily := by
  refine ⟨?_, ?_, f10BundleTransactionExact⟩
  · intro unsigned truncate
    let high : Word := 0x3000 ||| (if unsigned then 0x200 else 0) ||| (if truncate then 0x400 else 0)
    refine ⟨0x000000002000000c, high, 1, ?_⟩
    cases unsigned <;> cases truncate <;>
      unfold f10Encoding FullDecodeSpec.aBundleEncoding FullDecodeSpec.formUnit
        FullDecodeSpec.aEncoding <;> decide
  · intro unsigned
    cases unsigned
    · exact IA64FpPublication.publish_FCVT_FX
    · exact IA64FpPublication.publish_FCVT_FXU

end IA64FpNativeConversion
