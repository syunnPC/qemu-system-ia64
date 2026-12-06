/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FpNativeMerge

open IA64Alu FullDecodeSpec FullDecodeImplementation
open IA64.Floating (MergeForm Source canonicalSource sourceValue merge fixedZero natVal
  fpModifiedSet fpModifiedBit)
open IA64FpNativeLogical (State Outcome transition cTransition)
open IA64FpBitwise (Sources)
open IA64GenericTail (Abi ExitOptions)

def opcode : MergeForm → IA64FpBitwise.Opcode
  | .negativeSign => .FMERGE
  | .sign => .FMERGE_S
  | .signExp => .FMERGE_SE

def encoding (form : MergeForm) (low high : BitVec 64) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (IA64FpBitwise.encodingForm (opcode form)) low high index

theorem operandsAtBundle (form : MergeForm) (low high ip : BitVec 64) (index : BitVec 2)
    (admitted : encoding form low high index) :
    IA64FpBitwise.regs (IA64FpBitwise.decoder (opcode form) low high ip index) =
      IA64FpNativeLogical.sourceOperands (slotBits low high index) := by
  have decoded := (IA64FpBitwise.decoder_matches (opcode form) low high ip index).1
  obtain ⟨valid, bounded, unit, bits⟩ := admitted
  rw [decoded]
  simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits)]
  cases form <;> exact IA64FpNativeLogical.f9Fields _ _ _ _ _ _

def cStep (form : MergeForm) (i : Sources) (s : State) (qp knownLive : Bool)
    (a b : Source) (knownSets : BitVec 32) (enabled disabled : BitVec 2) : Outcome :=
  cTransition i s qp (decide (cDirectAllowed form a b)) knownLive
    (cMerge form a b) knownSets enabled disabled

theorem stepMatches (form : MergeForm) (i : Sources) (s : State) (qp knownLive : Bool)
    (a b : Source) (knownSets : BitVec 32) (enabled disabled : BitVec 2)
    (ha : canonicalSource a) (hb : canonicalSource b)
    (left : sourceValue a = s.write.fr i.first) (right : sourceValue b = s.write.fr i.second)
    (banks : enabled &&& disabled = 0)
    (knownPsr : (knownSets &&& fpModifiedSet i.destination) ≠ 0 →
      s.write.psr &&& fpModifiedBit i.destination = fpModifiedBit i.destination)
    (knownHigh : knownLive = true → s.write.live = true) :
    cStep form i s qp knownLive a b knownSets enabled disabled =
      transition i s qp disabled (merge form (s.write.fr i.first) (s.write.fr i.second)) := by
  unfold cStep
  rw [fmerge_value _ _ _ ha hb, left, right]
  exact IA64FpNativeLogical.transitionMatches _ _ _ _ _ _ _ _ _ banks knownPsr knownHigh

def Publication (form : MergeForm) : Prop :=
  ∀ (s : IA64Slot.State) (o : AluSlotOptions) (f : IA64FpBitwise.Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (low high ip : BitVec 64) (index : BitVec 2),
    IA64FpBitwise.cBundle s o f host abi exit site (opcode form) low high ip index =
      IA64FpBitwise.expectedBundle s o f abi exit site (opcode form) low high ip index ∧
    (encoding form low high index →
      (IA64FpBitwise.cBundle s o f host abi exit site (opcode form) low high ip index).isSome = true)

def Executes (form : MergeForm) : Prop :=
  ∀ (i : Sources) (s : State) (qp knownLive : Bool) (a b : Source)
    (knownSets : BitVec 32) (enabled disabled : BitVec 2),
    canonicalSource a → canonicalSource b →
    sourceValue a = s.write.fr i.first → sourceValue b = s.write.fr i.second →
    enabled &&& disabled = 0 →
    ((knownSets &&& fpModifiedSet i.destination) ≠ 0 →
      s.write.psr &&& fpModifiedBit i.destination = fpModifiedBit i.destination) →
    (knownLive = true → s.write.live = true) →
    cStep form i s qp knownLive a b knownSets enabled disabled =
      transition i s qp disabled (merge form (s.write.fr i.first) (s.write.fr i.second))

def FormContract (form : MergeForm) : Prop :=
  (∃ low high index, encoding form low high index) ∧ Publication form ∧ Executes form ∧
  (∀ low high ip index, encoding form low high index →
    IA64FpBitwise.regs (IA64FpBitwise.decoder (opcode form) low high ip index) =
      IA64FpNativeLogical.sourceOperands (slotBits low high index))

private theorem formCorrect (form : MergeForm) : FormContract form := by
  refine ⟨?_, fun s o f host abi exit site =>
    IA64FpBitwise.bundlePublication s o f host abi exit site (opcode form), stepMatches form,
    operandsAtBundle form⟩
  let high : BitVec 64 := match form with
    | .negativeSign => 0x2210
    | .sign => 0x2010
    | .signExp => 0x2410
  refine ⟨0x182000000000000c#64, high, 1, ?_⟩
  cases form <;> unfold encoding opcode IA64FpBitwise.encodingForm aBundleEncoding formUnit aEncoding <;> decide

def Family : Prop := FormContract .negativeSign ∧ FormContract .sign ∧ FormContract .signExp

theorem family : Family := ⟨formCorrect .negativeSign, formCorrect .sign, formCorrect .signExp⟩

inductive Alias where
  | abs | neg | negabs | mov
  deriving DecidableEq

def aliasForm : Alias → MergeForm
  | .abs | .mov => .sign
  | .neg | .negabs => .negativeSign

def usesZero : Alias → Bool
  | .abs | .negabs => true
  | .mov | .neg => false

def aliasEncoding (alias : Alias) (low high : BitVec 64) (index : BitVec 2) : Prop :=
  let i := IA64FpNativeLogical.sourceOperands (slotBits low high index)
  encoding (aliasForm alias) low high index ∧ i.first = (if usesZero alias then 0 else i.second)

def aliasValue (alias : Alias) (value : IA64.Floating.Register) : IA64.Floating.Register :=
  if value = natVal then natVal else
  let sign := IA64.Floating.sign value
  let tail := value.extractLsb' 0 81
  match alias with
  | .abs => 0#1 ++ tail
  | .neg => (~~~sign) ++ tail
  | .negabs => 1#1 ++ tail
  | .mov => value

theorem aliasValueMatches (alias : Alias) (value : IA64.Floating.Register) :
    merge (aliasForm alias) (if usesZero alias then fixedZero else value) value =
      aliasValue alias value := by
  cases alias <;> unfold aliasValue merge IA64.Floating.mergeFields aliasForm usesZero fixedZero natVal IA64.Floating.sign IA64.Floating.exponent IA64.Floating.significand <;>
    bv_decide

def AliasContract (alias : Alias) : Prop :=
  (∃ low high index, aliasEncoding alias low high index) ∧ FormContract (aliasForm alias) ∧
  (∀ value, merge (aliasForm alias) (if usesZero alias then fixedZero else value) value =
      aliasValue alias value)

private theorem aliasCorrect (alias : Alias) : AliasContract alias := by
  refine ⟨?_, formCorrect (aliasForm alias), aliasValueMatches alias⟩
  let low : BitVec 64 := if usesZero alias then 0x2000000000000c else 0x202000000000000c
  let high : BitVec 64 := match aliasForm alias with
    | .negativeSign => 0x2210
    | _ => 0x2010
  refine ⟨low, high, 1, ?_⟩
  cases alias <;> unfold aliasEncoding aliasForm encoding opcode IA64FpBitwise.encodingForm aBundleEncoding formUnit aEncoding <;> decide

theorem absFamily : AliasContract .abs := aliasCorrect .abs
theorem negFamily : AliasContract .neg := aliasCorrect .neg
theorem negabsFamily : AliasContract .negabs := aliasCorrect .negabs
theorem moveFamily : AliasContract .mov := aliasCorrect .mov

end IA64FpNativeMerge
