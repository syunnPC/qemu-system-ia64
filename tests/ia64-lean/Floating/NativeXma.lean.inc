/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FpNativeXma

open IA64.Floating
open IA64GenericTail (Abi ExitOptions)

def opcode : XmaForm → IA64XmaPublication.Opcode
  | .low => .XMA_L
  | .signedHigh => .XMA_H
  | .unsignedHigh => .XMA_HU
  | .unsignedMultiply => .XMPY_HU

private theorem formatMatches (form : XmaForm) :
    IA64XmaPublication.format (opcode form) = f2Form form := by
  cases form <;> rfl

def Publication (form : XmaForm) : Prop :=
  ∀ (s : IA64Slot.State) (o : IA64Alu.AluSlotOptions) (f : IA64XmaPublication.Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions)
    (site : Nat) (low high ip : Word) (index : BitVec 2),
    IA64XmaPublication.cBundle s o f host abi exit site (opcode form) low high ip index =
      IA64XmaPublication.expectedBundle s o f abi exit site (opcode form) low high ip index ∧
    (f2Encoding form low high index →
      (IA64XmaPublication.cBundle s o f host abi exit site (opcode form) low high ip index).isSome = true)

private theorem publication (form : XmaForm) : Publication form := by
  intro s o f host abi exit site low high ip index
  simpa only [f2Encoding, formatMatches] using
    IA64XmaPublication.bundlePublication s o f host abi exit site (opcode form) low high ip index

def Semantics (form : XmaForm) : Prop :=
  ∀ (low high ip : Word) (index : BitVec 2) (c : XmaContext) (cache : XmaCache) (s : FpWriteState),
    f2Encoding form low high index → XmaEntryFacts c s →
    let instruction := f2Fields (FullDecodeSpec.slotBits low high index) ip index
    (prepareF2 c.predicates s.psr instruction = .dispatch →
      XmaWriteFacts c cache s instruction.operands.destination) →
    cF2Bundle low high ip index c cache s = some (f2Step form instruction c s)

def Routes (form : XmaForm) : Prop :=
  (∃ low high index, f2Encoding form low high index) ∧ Publication form ∧ Semantics form

private theorem route (form : XmaForm) (witness : ∃ low high index, f2Encoding form low high index) :
    Routes form :=
  ⟨witness, publication form, f2BundleRefines form⟩

/-- The architected unsigned-high result agrees with the generator's separate
    XMPY.HU dispatch when the guest uses f0 as the addend. -/
theorem unsignedAlias (a b : Register) :
    xmaRegister .unsignedMultiply a b fixedZero = xmaRegister .unsignedHigh a b fixedZero := by
  rfl

def Family : Prop :=
  Routes .low ∧ Routes .signedHigh ∧ Routes .unsignedHigh ∧ Routes .unsignedMultiply ∧
  (∀ a b, xmaRegister .unsignedMultiply a b fixedZero = xmaRegister .unsignedHigh a b fixedZero)

private theorem nonempty (form : XmaForm) : ∃ low high index, f2Encoding form low high index := by
  let low : BitVec 64 := if form = .unsignedMultiply then 0x2000000000000c else 0x182000000000000c
  let high : BitVec 64 := match form with
    | .low => 0x740814
    | .signedHigh => 0x770814
    | .unsignedHigh | .unsignedMultiply => 0x760814
  refine ⟨low, high, 1, ?_⟩
  cases form <;>
    unfold f2Encoding f2Form FullDecodeSpec.aBundleEncoding FullDecodeSpec.formUnit FullDecodeSpec.aEncoding <;>
    decide

theorem family : Family :=
  ⟨route .low (nonempty .low), route .signedHigh (nonempty .signedHigh),
   route .unsignedHigh (nonempty .unsignedHigh), route .unsignedMultiply (nonempty .unsignedMultiply),
   unsignedAlias⟩

def multiplyForm (unsigned high : Bool) : XmaForm :=
  if high then (if unsigned then .unsignedMultiply else .signedHigh) else .low

def multiplyEncoding (unsigned high : Bool) (low bits : Word) (index : BitVec 2) : Prop :=
  f2Encoding (multiplyForm unsigned high) low bits index ∧
    (FullDecodeSpec.slotBits low bits index).extractLsb' 13 7 = 0

def productResult (unsigned high : Bool) (a b : Register) : Register :=
  if a = natVal ∨ b = natVal then natVal else
  let x := significand a
  let y := significand b
  let product : BitVec 128 :=
    if high && unsigned then x.zeroExtend 128 * y.zeroExtend 128
    else x.signExtend 128 * y.signExtend 128
  integerRegister (if high then product.extractLsb' 64 64 else product.extractLsb' 0 64)

theorem multiplyValue (unsigned high : Bool) (a b : Register) :
    xmaRegister (multiplyForm unsigned high) a b fixedZero = productResult unsigned high a b := by
  cases high <;> cases unsigned <;> simp [multiplyForm, productResult, xmaRegister, xmaPayload,
    fixedZero, natVal, significand]

def MultiplyFamily : Prop :=
  Family ∧
  (∀ unsigned high, ∃ low bits index, multiplyEncoding unsigned high low bits index) ∧
  (∀ unsigned high a b,
    xmaRegister (multiplyForm unsigned high) a b fixedZero = productResult unsigned high a b)

theorem multiplyFamily : MultiplyFamily := by
  refine ⟨family, ?_, multiplyValue⟩
  intro unsigned high
  let bits : Word := if high then (if unsigned then 0x760814 else 0x770814) else 0x740814
  refine ⟨0x2000000000000c#64, bits, 1, ?_⟩
  cases high <;> cases unsigned <;>
    simp only [multiplyEncoding, multiplyForm, Bool.false_eq_true, if_false, if_true] <;>
    unfold f2Encoding f2Form FullDecodeSpec.aBundleEncoding FullDecodeSpec.formUnit
      FullDecodeSpec.aEncoding <;> decide

end IA64FpNativeXma
