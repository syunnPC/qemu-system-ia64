/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FpNativeLogical

open IA64Alu FullDecodeSpec FullDecodeImplementation
open IA64.Floating (BitwiseForm Source canonicalSource sourceValue bitwiseRegister
  fpModifiedSet fpModifiedBit markFpModified)
open IA64FpBitwise (Sources)
open IA64GenericTail (Abi ExitOptions)

inductive Form where
  | and | andComplement | or | xor | mixLR | mixR | mixL
  | swap | swapNegLeft | swapNegRight | extendRight | extendLeft
  deriving DecidableEq

def opcode : Form → IA64FpBitwise.Opcode
  | .and => .FAND
  | .andComplement => .FANDCM
  | .or => .FOR
  | .xor => .FXOR
  | .mixLR => .FMIX_LR
  | .mixR => .FMIX_R
  | .mixL => .FMIX_L
  | .swap => .FSWAP
  | .swapNegLeft => .FSWAP_NL
  | .swapNegRight => .FSWAP_NR
  | .extendRight => .FSXT_R
  | .extendLeft => .FSXT_L

def computation : Form → BitwiseForm
  | .and => .band
  | .andComplement => .bandComplement
  | .or => .bor
  | .xor => .bxor
  | .mixLR => .mixLR
  | .mixR => .mixR
  | .mixL => .mixL
  | .swap => .swap
  | .swapNegLeft => .swapNegLeft
  | .swapNegRight => .swapNegRight
  | .extendRight => .extendRight
  | .extendLeft => .extendLeft

def encoding (form : Form) (low high : BitVec 64) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (IA64FpBitwise.encodingForm (opcode form)) low high index

def sourceOperands (raw : Slot) : Sources :=
  ⟨raw.extractLsb' 6 7, raw.extractLsb' 13 7, raw.extractLsb' 20 7⟩

theorem f9Fields (major : BitVec 4) (x6 : BitVec 6)
    (unit : UnitCode) (raw : Slot) (ip : BitVec 64) (index : BitVec 8) :
    IA64FpBitwise.regs (aRecord (.f9 major x6) unit raw ip index) = sourceOperands raw := by
  dsimp only [IA64FpBitwise.regs, sourceOperands, aRecord, aR1, aR2, aR3, aQualifier, reg]
  generalize aRecordTail (.f9 major x6) raw = tail
  simp only [Sources.mk.injEq]
  bv_decide

private theorem selectedOperands (form : Form) (low high ip : BitVec 64) (index : BitVec 2)
    (admitted : encoding form low high index) :
    IA64FpBitwise.regs (IA64FpBitwise.decoder (opcode form) low high ip index) =
      sourceOperands (slotBits low high index) := by
  have decoded := (IA64FpBitwise.decoder_matches (opcode form) low high ip index).1
  obtain ⟨valid, bounded, unit, bits⟩ := admitted
  rw [decoded]
  simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits)]
  cases form <;> exact f9Fields _ _ _ _ _ _

def cDisabled (i : Sources) (enabled disabled : BitVec 2) : BitVec 2 :=
  (IA64FpPublication.cBank i.first ||| IA64FpPublication.cBank i.second |||
    IA64FpPublication.cBank i.destination) &&& (~~~enabled) &&& disabled

def disabledBits (i : Sources) (disabled : BitVec 2) : BitVec 2 :=
  (IA64FpPublication.referenceBank i.first ||| IA64FpPublication.referenceBank i.second |||
    IA64FpPublication.referenceBank i.destination) &&& disabled

theorem disabledMatches (i : Sources) (enabled disabled : BitVec 2)
    (sound : enabled &&& disabled = 0) : cDisabled i enabled disabled = disabledBits i disabled := by
  unfold cDisabled disabledBits
  simp only [IA64FpPublication.bank_matches]
  generalize (IA64FpPublication.referenceBank i.first ||| IA64FpPublication.referenceBank i.second |||
    IA64FpPublication.referenceBank i.destination) = banks
  bv_decide

structure State where
  write : FpWriteState
  fpsr : BitVec 64

inductive Outcome where
  | unchanged (s : State)
  | illegal (s : State)
  | disabled (isr : BitVec 2) (s : State)
  | completed (s : State)

def cTransition (i : Sources) (s : State) (qp direct knownLive : Bool)
    (value : IA64.Floating.Register) (knownSets : BitVec 32) (enabled disabled : BitVec 2) : Outcome :=
  if !qp then .unchanged s
  else if i.destination ≤ 1 then .illegal s
  else if cDisabled i enabled disabled ≠ 0 then .disabled (cDisabled i enabled disabled) s
  else
    let written := cProjectedWrite s.write i.destination value direct knownSets knownLive
    .completed {s with write := written}

def transition (i : Sources) (s : State) (qp : Bool) (disabled : BitVec 2)
    (value : IA64.Floating.Register) : Outcome :=
  if !qp then .unchanged s
  else if i.destination = 0 ∨ i.destination = 1 then .illegal s
  else if disabledBits i disabled ≠ 0 then .disabled (disabledBits i disabled) s
  else .completed {s with write := ⟨fun index => if index = i.destination then value else s.write.fr index,
      markFpModified i.destination s.write.psr, s.write.live || decide (32 ≤ i.destination)⟩}

theorem transitionMatches (i : Sources) (s : State) (qp direct knownLive : Bool)
    (value : IA64.Floating.Register) (knownSets : BitVec 32) (enabled disabled : BitVec 2)
    (banks : enabled &&& disabled = 0)
    (knownPsr : (knownSets &&& fpModifiedSet i.destination) ≠ 0 →
      s.write.psr &&& fpModifiedBit i.destination = fpModifiedBit i.destination)
    (knownHigh : knownLive = true → s.write.live = true) :
    cTransition i s qp direct knownLive value knownSets enabled disabled =
      transition i s qp disabled value := by
  unfold cTransition transition
  rw [disabledMatches i enabled disabled banks]
  have fixed : i.destination ≤ 1 ↔ i.destination = 0 ∨ i.destination = 1 := by bv_decide
  split
  · rfl
  · by_cases target : i.destination ≤ 1
    · simp only [if_pos target, if_pos (fixed.mp target)]
    · simp only [if_neg target, if_neg (fun h => target (fixed.mpr h))]
      split
      · rfl
      · unfold cProjectedWrite
        rw [if_neg target]
        cases direct
        · rw [if_neg (by decide), helperMark_matches]
        · rw [if_pos (by decide), tcgMark_matches _ _ _ _ _ knownPsr knownHigh]

def cStep (form : Form) (i : Sources) (s : State) (qp aOrphan bOrphan knownLive : Bool)
    (a b : Source) (knownSets : BitVec 32) (enabled disabled : BitVec 2) : Outcome :=
  let direct := decide (cBitwiseFast a aOrphan ∧ cBitwiseFast b bOrphan)
  let value := cBitwise (computation form) a b aOrphan bOrphan (i.first == i.second)
  cTransition i s qp direct knownLive value knownSets enabled disabled

def sdmStep (form : Form) (i : Sources) (s : State) (qp : Bool) (disabled : BitVec 2) : Outcome :=
  transition i s qp disabled (bitwiseRegister (computation form) (s.write.fr i.first) (s.write.fr i.second))

theorem stepMatches (form : Form) (i : Sources) (s : State) (qp aOrphan bOrphan knownLive : Bool)
    (a b : Source) (knownSets : BitVec 32) (enabled disabled : BitVec 2)
    (ha : canonicalSource a) (hb : canonicalSource b)
    (left : sourceValue a = s.write.fr i.first) (right : sourceValue b = s.write.fr i.second)
    (alias : i.first = i.second → a = b)
    (banks : enabled &&& disabled = 0)
    (knownPsr : (knownSets &&& fpModifiedSet i.destination) ≠ 0 →
      s.write.psr &&& fpModifiedBit i.destination = fpModifiedBit i.destination)
    (knownHigh : knownLive = true → s.write.live = true) :
    cStep form i s qp aOrphan bOrphan knownLive a b knownSets enabled disabled =
      sdmStep form i s qp disabled := by
  unfold cStep sdmStep
  have same : (i.first == i.second) = true → a = b := fun h => alias (beq_iff_eq.mp h)
  rw [f9_bitwise_value _ _ _ _ _ _ ha hb same, left, right]
  exact transitionMatches _ _ _ _ _ _ _ _ _ banks knownPsr knownHigh

def Publication (form : Form) : Prop :=
  ∀ (s : IA64Slot.State) (o : AluSlotOptions) (f : IA64FpBitwise.Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (low high ip : BitVec 64) (index : BitVec 2),
    IA64FpBitwise.cBundle s o f host abi exit site (opcode form) low high ip index =
      IA64FpBitwise.expectedBundle s o f abi exit site (opcode form) low high ip index ∧
    (encoding form low high index →
      (IA64FpBitwise.cBundle s o f host abi exit site (opcode form) low high ip index).isSome = true)

def Family (form : Form) : Prop :=
  (∃ low high index, encoding form low high index) ∧ Publication form ∧
  (∀ low high ip index, encoding form low high index →
    IA64FpBitwise.regs (IA64FpBitwise.decoder (opcode form) low high ip index) =
      sourceOperands (slotBits low high index)) ∧
  (∀ (i : Sources) (s : State) (qp aOrphan bOrphan knownLive : Bool)
      (a b : Source) (knownSets : BitVec 32) (enabled disabled : BitVec 2),
    canonicalSource a → canonicalSource b →
    sourceValue a = s.write.fr i.first → sourceValue b = s.write.fr i.second →
    (i.first = i.second → a = b) → enabled &&& disabled = 0 →
    ((knownSets &&& fpModifiedSet i.destination) ≠ 0 →
      s.write.psr &&& fpModifiedBit i.destination = fpModifiedBit i.destination) →
    (knownLive = true → s.write.live = true) →
    cStep form i s qp aOrphan bOrphan knownLive a b knownSets enabled disabled =
      sdmStep form i s qp disabled)

theorem family (form : Form) (witness : ∃ low high index, encoding form low high index) :
    Family form :=
  ⟨witness, fun s o f host abi exit site =>
    IA64FpBitwise.bundlePublication s o f host abi exit site (opcode form),
    selectedOperands form, stepMatches form⟩

private theorem nonempty (form : Form) : ∃ low high index, encoding form low high index := by
  let high : BitVec 64 := match form with
    | .and => 0x5810
    | .andComplement => 0x5a10
    | .or => 0x5c10
    | .xor => 0x5e10
    | .mixLR => 0x7210
    | .mixR => 0x7410
    | .mixL => 0x7610
    | .swap => 0x6810
    | .swapNegLeft => 0x6a10
    | .swapNegRight => 0x6c10
    | .extendRight => 0x7810
    | .extendLeft => 0x7a10
  refine ⟨0x182000000000000c#64, high, 1, ?_⟩
  cases form <;> unfold encoding opcode IA64FpBitwise.encodingForm aBundleEncoding formUnit aEncoding <;> decide

theorem band : Family .and := family .and (nonempty .and)
theorem bandComplement : Family .andComplement := family .andComplement (nonempty .andComplement)
theorem bor : Family .or := family .or (nonempty .or)
theorem bxor : Family .xor := family .xor (nonempty .xor)

def MixFamily : Prop := Family .mixLR ∧ Family .mixR ∧ Family .mixL

theorem mix : MixFamily :=
  ⟨family .mixLR (nonempty .mixLR), family .mixR (nonempty .mixR), family .mixL (nonempty .mixL)⟩

def SwapFamily : Prop := Family .swap ∧ Family .swapNegLeft ∧ Family .swapNegRight

theorem swap : SwapFamily :=
  ⟨family .swap (nonempty .swap), family .swapNegLeft (nonempty .swapNegLeft),
    family .swapNegRight (nonempty .swapNegRight)⟩

def ExtendFamily : Prop := Family .extendRight ∧ Family .extendLeft

theorem extend : ExtendFamily :=
  ⟨family .extendRight (nonempty .extendRight), family .extendLeft (nonempty .extendLeft)⟩

end IA64FpNativeLogical
