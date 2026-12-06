/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FpNativeParallelMerge
set_option maxHeartbeats 2000000
set_option exponentiation.threshold 512

open IA64.Floating
open IA64FpNativeLogical (State cTransition transition sourceOperands)
open IA64FpBitwise (Sources)
open IA64GenericTail (Abi ExitOptions)
open FullDecodeSpec FullDecodeImplementation

inductive Form where
  | negativeSign | sign | signExp
  deriving DecidableEq

inductive Route where
  | mergeNeg | mergeSign | mergeSignExp | negate | absolute | negativeAbsolute
  deriving DecidableEq

def opcode : Route → IA64FpBitwise.Opcode
  | .mergeNeg => .FPMERGE
  | .mergeSign => .FPMERGE_S
  | .mergeSignExp => .FPMERGE_SE
  | .negate => .FPNEG
  | .absolute => .FPABS
  | .negativeAbsolute => .FPNEGABS

def form : Route → Form
  | .mergeSign | .absolute => .sign
  | .mergeNeg | .negativeAbsolute | .negate => .negativeSign
  | .mergeSignExp => .signExp

def extension : Form → BitVec 6
  | .negativeSign => 0x11
  | .sign => 0x10
  | .signExp => 0x12

def selected (kind : Form) (i : Sources) : Route :=
  match kind with
  | .sign => if i.first = 0#7 then .absolute else .mergeSign
  | .negativeSign => if i.first = 0#7 then .negativeAbsolute
      else if i.first = i.second then .negate else .mergeNeg
  | .signExp => .mergeSignExp

def format (r : Route) : FullDecodeSpec.Form := IA64FpBitwise.encodingForm (opcode r)

def encoding (r : Route) (low high : BitVec 64) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format r) low high index

def sdmEncoding (kind : Form) (low high : BitVec 64) (index : BitVec 2) : Prop :=
  let bits := slotBits low high index
  let code := templateBits low
  validTemplate code = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index = fUnit ∧
    bits.extractLsb' 37 4 = 1 ∧ bits.extractLsb' 33 1 = 0 ∧
    bits.extractLsb' 27 6 = extension kind

theorem partition (kind : Form) (low high : BitVec 64) (index : BitVec 2) :
    sdmEncoding kind low high index ↔
      encoding (selected kind (sourceOperands (slotBits low high index))) low high index := by
  let raw := slotBits low high index
  let i := sourceOperands raw
  change sdmEncoding kind low high index ↔ encoding (selected kind i) low high index
  cases kind <;> by_cases zero : i.first = 0#7 <;> by_cases same : i.first = i.second <;>
    simp only [selected]
  all_goals
    first | rw [if_pos zero] | rw [if_neg zero] | skip
    first | rw [if_pos same] | rw [if_neg same] | skip
    simp only [sdmEncoding, encoding, format, opcode, extension, aBundleEncoding,
      formUnit, aEncoding, IA64FpBitwise.encodingForm, fpMergeAliasEncoding]
  all_goals
    have z : (slotBits low high index).extractLsb' 13 7 = 0#7 ↔ i.first = 0#7 := Iff.rfl
    have e : (slotBits low high index).extractLsb' 13 7 =
        (slotBits low high index).extractLsb' 20 7 ↔ i.first = i.second := Iff.rfl
    simp [z, e, zero, same, and_assoc]
  all_goals
    intro _ _ _ _ _ _ h
    exact zero (same.trans h)

def registerFields (route : Route) (raw : Slot) : Sources :=
  match route with
  | .mergeNeg | .mergeSign | .mergeSignExp => sourceOperands raw
  | .negate | .absolute | .negativeAbsolute => ⟨raw.extractLsb' 6 7, raw.extractLsb' 20 7, 0⟩

private theorem aliasFields (alias : FpMergeAlias) (unit : UnitCode) (raw : Slot)
    (ip : BitVec 64) (index : BitVec 8) :
    IA64FpBitwise.regs (aRecord (.fpMergeAlias alias) unit raw ip index) =
      ⟨raw.extractLsb' 6 7, raw.extractLsb' 20 7, 0⟩ := by
  dsimp only [IA64FpBitwise.regs, aRecord, aR1, aR2, aR3, aQualifier, reg]
  generalize aRecordTail (.fpMergeAlias alias) raw = tail
  simp only [Sources.mk.injEq]
  bv_decide

theorem decodedOperands (route : Route) (low high ip : BitVec 64) (index : BitVec 2)
    (admitted : encoding route low high index) :
    IA64FpBitwise.regs (IA64FpBitwise.decoder (opcode route) low high ip index) =
      registerFields route (slotBits low high index) := by
  have decoded := (IA64FpBitwise.decoder_matches (opcode route) low high ip index).1
  change aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (IA64FpBitwise.encodingForm (opcode route)) low high index at admitted
  obtain ⟨valid, bounded, unit, bits⟩ := admitted
  rw [decoded]
  simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits)]
  cases route
  · exact IA64FpNativeLogical.f9Fields _ _ _ _ _ _
  · exact IA64FpNativeLogical.f9Fields _ _ _ _ _ _
  · exact IA64FpNativeLogical.f9Fields _ _ _ _ _ _
  · exact aliasFields _ _ _ _ _
  · exact aliasFields _ _ _ _ _
  · exact aliasFields _ _ _ _ _

def lane (kind : Form) (a b : BitVec 32) : BitVec 32 :=
  match kind with
  | .negativeSign => (~~~(a.extractLsb' 31 1)) ++ b.extractLsb' 0 31
  | .sign => a.extractLsb' 31 1 ++ b.extractLsb' 0 31
  | .signExp => a.extractLsb' 23 9 ++ b.extractLsb' 0 23

def merged (kind : Form) (a b : BitVec 64) : BitVec 64 :=
  lane kind (a.extractLsb' 32 32) (b.extractLsb' 32 32) ++ lane kind (a.extractLsb' 0 32) (b.extractLsb' 0 32)

def cMask (kind : Form) : BitVec 64 :=
  if kind = .signExp then 0xff800000ff800000 else 0x8000000080000000

def cPacked (r : Route) (a b : BitVec 64) : BitVec 64 :=
  match r with
  | .mergeNeg | .mergeSign | .mergeSignExp =>
    let mask := cMask (form r)
    let sign := (a &&& mask) ^^^ (if r = .mergeNeg then mask else 0)
    sign ||| (b &&& ~~~mask)
  | .negate => b ^^^ 0x8000000080000000
  | .absolute => b &&& 0x7fffffff7fffffff
  | .negativeAbsolute => b ||| 0x8000000080000000

theorem bitsMatch (kind : Form) (i : Sources) (a b : BitVec 64)
    (zero : i.first = 0#7 → a = 0) (equal : i.first = i.second → a = b) :
    cPacked (selected kind i) a b = merged kind a b := by
  by_cases atZero : i.first = 0#7
  · have value := zero atZero
    subst a
    all_goals
      cases kind <;> simp [selected, atZero, cPacked, cMask, merged, lane, form] <;> bv_decide
  · by_cases same : i.first = i.second
    · have values := equal same
      subst a
      cases kind <;> simp [selected, atZero, same, cPacked, cMask, merged, lane, form] <;> bv_decide
    · cases kind <;> simp [selected, atZero, same, cPacked, cMask, merged, lane, form] <;> bv_decide

def cValue (r : Route) (a b : Source) (aOrphan bOrphan : Bool) : Register :=
  let both := r = .mergeNeg ∨ r = .mergeSign ∨ r = .mergeSignExp
  if (both ∧ cIsNaT a) ∨ cIsNaT b then cSpillResult (cSpill cNatRegister)
  else
    let first := if cBitwiseFast a aOrphan then cFastSig a else cHelperSig a
    let second := if cBitwiseFast b bOrphan then cFastSig b else cHelperSig b
    cIntegerRegister (cPacked r first second)

def sdmValue (kind : Form) (a b : Register) : Register :=
  if a = natVal ∨ b = natVal then natVal
  else integerRegister (merged kind (significand a) (significand b))

theorem valueMatch (kind : Form) (i : Sources) (a b : Source) (aOrphan bOrphan : Bool)
    (ha : canonicalSource a) (hb : canonicalSource b)
    (zero : i.first = 0#7 → a = .zero) (equal : i.first = i.second → a = b) :
    cValue (selected kind i) a b aOrphan bOrphan = sdmValue kind (sourceValue a) (sourceValue b) := by
  have payload (value : Source) (orphan : Bool) :
      (if cBitwiseFast value orphan then cFastSig value else cHelperSig value) =
        significand (sourceValue value) := by
    split
    · exact cFastSig_matches _ _ ‹_›
    · exact cHelperSig_matches _
  have bits := bitsMatch kind i (significand (sourceValue a)) (significand (sourceValue b))
    (fun h => by rw [zero h]; rfl) (fun h => by rw [equal h])
  have nat : let r := selected kind i
      let both := r = .mergeNeg ∨ r = .mergeSign ∨ r = .mergeSignExp
      ((both ∧ cIsNaT a) ∨ cIsNaT b) ↔ sourceValue a = natVal ∨ sourceValue b = natVal := by
    simp only [cIsNaT_matches _ ha, cIsNaT_matches _ hb]
    by_cases atZero : i.first = 0#7
    · rw [zero atZero]
      cases kind <;> simp [selected, atZero, sourceValue, fixedZero, natVal]
    · by_cases same : i.first = i.second
      · rw [equal same]
        cases kind <;> simp [selected, atZero, same]
      · cases kind <;> simp [selected, atZero, same]
  unfold cValue sdmValue
  simp only [nat, payload, cInteger_matches, bits]
  split
  · rw [cSpillResult_matches, cNaT_matches, spillBits, fillSpill]
  · rfl

def Publication : Prop :=
  ∀ (s : IA64Slot.State) (o : IA64Alu.AluSlotOptions) (f : IA64FpBitwise.Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (r : Route) (low high ip : BitVec 64) (index : BitVec 2),
    IA64FpBitwise.cBundle s o f host abi exit site (opcode r) low high ip index =
      IA64FpBitwise.expectedBundle s o f abi exit site (opcode r) low high ip index ∧
    (encoding r low high index →
      (IA64FpBitwise.cBundle s o f host abi exit site (opcode r) low high ip index).isSome = true)

def Exec : Prop :=
  ∀ (kind : Form) (i : Sources) (s : State) (qp fast aOrphan bOrphan knownLive : Bool)
      (a b : Source) (knownSets : BitVec 32) (enabled disabled : BitVec 2),
    canonicalSource a → canonicalSource b →
    sourceValue a = s.write.fr i.first → sourceValue b = s.write.fr i.second →
    (i.first = 0#7 → a = .zero) → (i.first = i.second → a = b) →
    enabled &&& disabled = 0 →
    ((knownSets &&& fpModifiedSet i.destination) ≠ 0 →
      s.write.psr &&& fpModifiedBit i.destination = fpModifiedBit i.destination) →
    (knownLive = true → s.write.live = true) →
    cTransition i s qp fast knownLive (cValue (selected kind i) a b aOrphan bOrphan)
      knownSets enabled disabled =
      transition i s qp disabled (sdmValue kind (s.write.fr i.first) (s.write.fr i.second))

theorem execute : Exec := by
  intro kind i s qp fast aOrphan bOrphan knownLive a b knownSets enabled disabled ha hb left right zero equal banks psr live
  rw [valueMatch _ _ _ _ _ _ ha hb zero equal, left, right]
  exact IA64FpNativeLogical.transitionMatches _ _ _ _ _ _ _ _ _ banks psr live

def Family : Prop :=
  (∀ r : Route, ∃ low high index, encoding r low high index) ∧ Publication ∧ Exec ∧
  (∀ route low high ip index, encoding route low high index →
    IA64FpBitwise.regs (IA64FpBitwise.decoder (opcode route) low high ip index) =
      registerFields route (slotBits low high index)) ∧
  (∀ kind low high index, sdmEncoding kind low high index ↔
    encoding (selected kind (sourceOperands (slotBits low high index))) low high index)

private theorem nonempty (r : Route) : ∃ low high index, encoding r low high index := by
  let low : BitVec 64 := match r with
    | .absolute | .negativeAbsolute => 0x2000000000000c
    | .negate => 0x202000000000000c
    | _ => 0x182000000000000c
  let high : BitVec 64 := match form r with
    | .negativeSign => 0x82210
    | .sign => 0x82010
    | .signExp => 0x82410
  refine ⟨low, high, 1, ?_⟩
  cases r <;> unfold encoding format opcode IA64FpBitwise.encodingForm aBundleEncoding
    formUnit aEncoding <;> decide

theorem family : Family :=
  ⟨nonempty, fun s o f host abi exit site r =>
    IA64FpBitwise.bundlePublication s o f host abi exit site (opcode r), execute, decodedOperands, partition⟩

def AliasFamily (route : Route) : Prop := (∃ low high index, encoding route low high index) ∧ Family

theorem absolute : AliasFamily .absolute := ⟨nonempty .absolute, family⟩
theorem negate : AliasFamily .negate := ⟨nonempty .negate, family⟩
theorem negativeAbsolute : AliasFamily .negativeAbsolute := ⟨nonempty .negativeAbsolute, family⟩

end IA64FpNativeParallelMerge
