/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.FixedRound

abbrev Outcome := Nat × Bool × Bool

-- Exact dyadic rounding. The parity test chooses even at the midpoint.
def roundDyadic (mag denominator : Nat) (negative : Bool) (mode : BitVec 2) : Outcome :=
  let q := mag / denominator
  let r := mag % denominator
  let inexact := decide (r ≠ 0)
  let up := if mode == 0 then
    decide (denominator < 2*r ∨ (2*r = denominator ∧ q % 2 = 1))
  else inexact && IA64.Floating.FiniteRounding.directed negative mode
  (q + if up then 1 else 0, inexact, up)

def cDiscarded (mag : BitVec 64) (shift : Nat) : Nat :=
  (mag &&& (((1 : BitVec 64) <<< shift) - 1)).toNat

def cRoundRight (mag : BitVec 64) (shift : Nat) (negative : Bool) (mode : BitVec 2) : Outcome :=
  let (upper, lost, nearest) :=
    if shift = 0 then (mag.toNat, false, false)
    else if shift < 64 then
      let upper := (mag >>> shift).toNat
      let rest := cDiscarded mag shift
      let half := 2^(shift - 1)
      (upper, decide (rest ≠ 0), decide (half < rest ∨ (rest = half ∧ upper % 2 = 1)))
    else if shift = 64 then
      (0, mag != 0, decide (2^63 < mag.toNat))
    else (0, mag != 0, false)
  let increment := if mode == 0 then nearest else lost && IA64.Floating.FiniteRounding.directed negative mode
  (upper + if increment then 1 else 0, lost, increment)

private theorem discardedEq (mag : BitVec 64) (shift : Nat) (small : shift < 64) :
    cDiscarded mag shift = mag.toNat % 2^shift := by
  have powerBound : 2^shift < 2^64 := (Nat.pow_lt_pow_iff_right (by decide)).2 small
  have pos : 0 < 2^shift := Nat.two_pow_pos shift
  have shifted : ((1 : BitVec 64) <<< shift).toNat = 2^shift := by
    rw [BitVec.toNat_shiftLeft, Nat.shiftLeft_eq]
    simpa using Nat.mod_eq_of_lt powerBound
  have mask : (((1 : BitVec 64) <<< shift) - 1).toNat = 2^shift - 1 := by
    rw [BitVec.toNat_sub, shifted]
    have reduced : 2^64 - (1 : BitVec 64).toNat + 2^shift = 2^64 + (2^shift - 1) := by simp; omega
    rw [reduced, Nat.add_mod_left, Nat.mod_eq_of_lt (by omega)]
  rw [cDiscarded, BitVec.toNat_and, mask, Nat.and_two_pow_sub_one_eq_mod]

theorem cRoundRight_exact (mag : BitVec 64) (shift : Nat) (negative : Bool) (mode : BitVec 2) :
    cRoundRight mag shift negative mode = roundDyadic mag.toNat (2^shift) negative mode := by
  by_cases isZero : shift = 0
  · subst shift
    by_cases modeZero : mode = 0 <;> simp [cRoundRight, roundDyadic, modeZero, Nat.mod_one]
  by_cases small : shift < 64
  · have splitPower : 2^shift = 2*2^(shift-1) := calc
      2^shift = 2^(shift-1+1) := congrArg (fun x : Nat => 2^x) (by omega)
      _ = 2*2^(shift-1) := by rw [Nat.pow_succ, Nat.mul_comm]
    have shifted : (mag >>> shift).toNat = mag.toNat / 2^shift := by
      rw [BitVec.toNat_ushiftRight, Nat.shiftRight_eq_div_pow]
    rw [cRoundRight, if_neg isZero, if_pos small, discardedEq mag shift small, shifted]
    unfold roundDyadic
    have comparator :
        (2^(shift-1) < mag.toNat % 2^shift ∨
          (mag.toNat % 2^shift = 2^(shift-1) ∧ (mag.toNat / 2^shift) % 2 = 1)) ↔
        (2^shift < 2*(mag.toNat % 2^shift) ∨
          (2*(mag.toNat % 2^shift) = 2^shift ∧ (mag.toNat / 2^shift) % 2 = 1)) := by omega
    simp only [comparator]
  have inexact : (mag != 0) = decide (mag.toNat ≠ 0) := by
    apply Bool.eq_iff_iff.mpr
    simp [BitVec.toNat_eq]
  by_cases full : shift = 64
  · subst shift
    have q := Nat.div_eq_of_lt mag.isLt
    have r := Nat.mod_eq_of_lt mag.isLt
    rw [cRoundRight, if_neg (by decide), if_neg small, if_pos rfl, roundDyadic, q, r, inexact]
    have mid : (2^63 < mag.toNat) ↔ (2^64 < 2*mag.toNat ∨ (2*mag.toNat = 2^64 ∧ 0%2=1)) := by omega
    simp only [mid]
  · have larger : 2^64 ≤ 2^(shift-1) := Nat.pow_le_pow_right (by decide) (by omega)
    have power : 2^shift = 2^(shift-1) * 2 := by
      have eq : shift - 1 + 1 = shift := by omega
      rw [← Nat.pow_succ]
      exact congrArg (fun x : Nat => 2^x) eq.symm
    have twice : 2*mag.toNat < 2^shift := by
      have upper := mag.isLt
      rw [power]
      omega
    have bound : mag.toNat < 2^shift := by omega
    rw [cRoundRight, if_neg isZero, if_neg small, if_neg full, roundDyadic,
      Nat.div_eq_of_lt bound, Nat.mod_eq_of_lt bound, inexact]
    simp [show ¬ 2^shift < 2*mag.toNat by omega, show 2*mag.toNat ≠ 2^shift by omega]


theorem roundDyadic_scale (mag den scale : Nat) (negative : Bool) (mode : BitVec 2)
    (positive : 0 < scale) :
    roundDyadic (mag*scale) (den*scale) negative mode = roundDyadic mag den negative mode := by
  unfold roundDyadic
  simp only [Nat.mul_div_mul_right mag den positive, Nat.mul_mod_mul_right]
  have nonzero : (mag % den * scale ≠ 0) ↔ (mag % den ≠ 0) := by
    simp [Nat.mul_eq_zero, show scale ≠ 0 by omega]
  have midpoint : den * scale < 2 * (mag % den * scale) ↔ den < 2*(mag % den) := by
    rw [← Nat.mul_assoc]
    exact ⟨Nat.lt_of_mul_lt_mul_right, fun h => Nat.mul_lt_mul_of_pos_right h positive⟩
  have halves : 2*(mag%den*scale) = den*scale ↔ 2*(mag%den) = den := by
    rw [← Nat.mul_assoc]
    exact ⟨Nat.eq_of_mul_eq_mul_right positive, fun h => congrArg (fun n => n*scale) h⟩
  simp only [nonzero, midpoint, halves]


def mathematicalRound (mag : Nat) (exp : Nat) (negative : Bool) (mode : BitVec 2) :
    Outcome :=
  if exp ≤ 65598 then roundDyadic mag (2^(65598-exp)) negative mode
  else roundDyadic (mag * 2^(exp-65598)) 1 negative mode

private theorem normalized (mag : BitVec 64) (nonzero : mag ≠ 0) :
    let k := cLeadingZeros mag
    (mag <<< k).toNat = mag.toNat * 2^k ∧ 2^63 ≤ mag.toNat * 2^k := by
  intro k
  have nz : mag.toNat ≠ 0 := fun eq => nonzero (BitVec.eq_of_toNat_eq eq)
  have logBound : mag.toNat.log2 < 64 := (Nat.log2_lt nz).mpr mag.isLt
  have kEq : k = 63 - mag.toNat.log2 := if_neg nonzero
  have places : mag.toNat.log2 + k = 63 := by omega
  have upper := Nat.mul_lt_mul_of_pos_right (Nat.lt_log2_self (n := mag.toNat)) (Nat.two_pow_pos k)
  have lower := Nat.mul_le_mul_right (2^k) (Nat.log2_self_le nz)
  rw [← Nat.pow_add, show mag.toNat.log2+1+k = 64 by omega] at upper
  rw [← Nat.pow_add, places] at lower
  exact ⟨by rw [BitVec.toNat_shiftLeft, Nat.shiftLeft_eq, Nat.mod_eq_of_lt upper], lower⟩

theorem cNormalizedRound_exact (mag : BitVec 64) (exp : Nat) (negative : Bool) (mode : BitVec 2)
    (nonzero : mag ≠ 0) (bounded : exp ≤ 65598 + cLeadingZeros mag) :
    let k := cLeadingZeros mag
    cRoundRight (mag <<< k) (65598+k-exp) negative mode =
      mathematicalRound mag.toNat exp negative mode := by
  intro k
  rw [cRoundRight_exact, (normalized mag nonzero).1]
  unfold mathematicalRound
  by_cases small : exp ≤ 65598
  · rw [if_pos small, show 65598+k-exp = (65598-exp)+k by omega, Nat.pow_add]
    exact roundDyadic_scale _ _ _ _ _ (Nat.two_pow_pos k)
  rw [if_neg small]
  let shift := 65598+k-exp
  have splitScale : (exp-65598) + shift = k := by omega
  rw [← roundDyadic_scale (mag.toNat * 2^(exp-65598)) 1 (2^shift)
    negative mode (Nat.two_pow_pos shift), Nat.one_mul, Nat.mul_assoc, ← Nat.pow_add, splitScale]

theorem aboveNormalizedRange (mag : BitVec 64) (exp : Nat)
    (nonzero : mag ≠ 0) (above : 65598 + cLeadingZeros mag < exp)
    (negative : Bool) (mode : BitVec 2) :
    2^64 ≤ (mathematicalRound mag.toNat exp negative mode).1 := by
  have over : ¬ exp ≤ 65598 := by omega
  let k := cLeadingZeros mag
  have large : k+1 ≤ exp-65598 := by omega
  have low := Nat.mul_le_mul_right 2 (normalized mag nonzero).2
  have mult := Nat.mul_le_mul_left mag.toNat (Nat.pow_le_pow_right Nat.zero_lt_two large)
  rw [Nat.pow_succ, ← Nat.mul_assoc] at mult
  have bound : 2^64 ≤ mag.toNat * 2^(exp-65598) := Nat.le_trans low mult
  have exactInteger (n : Nat) : (roundDyadic n 1 negative mode).1 = n := by
    by_cases nearest : mode = 0 <;> simp [roundDyadic, nearest, Nat.mod_one]
  rw [mathematicalRound, if_neg over, exactInteger]
  exact bound


abbrev FixedOutcome := BitVec 64 × Bool × Bool

def cPack (unsigned negative : Bool) (rounded : Outcome) : Option FixedOutcome :=
  let (n, inexact, away) := rounded
  if 2^64 - 1 < n then none
  else if unsigned then
    if negative && n != 0 then none else some (BitVec.ofNat 64 n, inexact, away)
  else if negative then
    if 2^63 < n then none else some (-BitVec.ofNat 64 n, inexact, away)
  else if 2^63-1 < n then none else some (BitVec.ofNat 64 n, inexact, away)

def sdmPack (unsigned negative : Bool) (rounded : Outcome) : Option FixedOutcome :=
  let (n, inexact, away) := rounded
  let i := if negative then -(Int.ofNat n) else Int.ofNat n
  let fits := if unsigned then 0 ≤ i ∧ i < (2^64 : Int)
              else -(2^63 : Int) ≤ i ∧ i < (2^63 : Int)
  if fits then some (BitVec.ofInt 64 i, inexact, away) else none

theorem packingExact (unsigned negative : Bool) (rounded : Outcome) :
    cPack unsigned negative rounded = sdmPack unsigned negative rounded := by
  obtain ⟨n, inexact, away⟩ := rounded
  cases unsigned <;> cases negative <;> dsimp [cPack, sdmPack]
  · by_cases overflow : 2^64-1 < n
    · rw [if_pos overflow, if_neg (by omega)]
    · rw [if_neg overflow]
      by_cases out : 2^63-1 < n
      · rw [if_pos out, if_neg (by omega)]
      · rw [if_neg out, if_pos (by omega)]
  · by_cases overflow : 2^64-1 < n
    · rw [if_pos overflow, if_neg (by omega)]
    · rw [if_neg overflow]
      by_cases out : 2^63 < n
      · rw [if_pos out, if_neg (by omega)]
      · rw [if_neg out, if_pos (by omega)]
        simp [BitVec.ofInt_neg]
  · by_cases overflow : 2^64-1 < n
    · rw [if_pos overflow, if_neg (by omega)]
    · rw [if_neg overflow, if_pos (by omega)]
  · by_cases overflow : 2^64-1 < n
    · rw [if_pos overflow, if_neg (by omega)]
    · rw [if_neg overflow]
      by_cases zero : n = 0
      · subst n
        simp
      · simp [zero, show ¬ (0 ≤ -(n : Int) ∧ -(n : Int) < 2^64) by omega]

def cIntegerCore (mag : BitVec 64) (exp : Nat) (negative unsigned : Bool)
    (mode : BitVec 2) : Option FixedOutcome :=
  if exp = cFxSpecialExp then none
  else if mag = 0 then some (0, false, false)
  else
    let e := if exp = 0 then cFxMinExponent else exp
    let k := cLeadingZeros mag
    if cFxIntegerExp+k < e then none
    else cPack unsigned negative (cRoundRight (mag <<< k) (cFxIntegerExp+k-e) negative mode)

def integerConversion (mag : BitVec 64) (exp : Nat) (negative unsigned : Bool)
    (mode : BitVec 2) : Option FixedOutcome :=
  if exp = 131071 then none
  else
    let e := if exp = 0 then 49153 else exp
    sdmPack unsigned negative (mathematicalRound mag.toNat e negative mode)

theorem cIntegerCore_exact (mag : BitVec 64) (exp : Nat) (negative unsigned : Bool)
    (mode : BitVec 2) :
    cIntegerCore mag exp negative unsigned mode = integerConversion mag exp negative unsigned mode := by
  have specialExp : cFxSpecialExp = 131071 := rfl
  have minExp : cFxMinExponent = 49153 := rfl
  have integerExp : cFxIntegerExp = 65598 := rfl
  by_cases special : exp = 131071
  · simp [cIntegerCore, integerConversion, specialExp, special]
  simp only [cIntegerCore, integerConversion, specialExp, minExp, integerExp, special, if_false]
  let e := if exp = 0 then 49153 else exp
  by_cases zero : mag = 0
  · subst mag
    unfold mathematicalRound roundDyadic
    by_cases small : e ≤ 65598 <;> by_cases m : mode = 0 <;> cases unsigned <;> cases negative <;>
      simp [e, sdmPack, m, small, Nat.two_pow_pos]
  rw [if_neg zero]
  by_cases above : 65598+cLeadingZeros mag < e
  · rw [if_pos above]
    have huge := aboveNormalizedRange mag e zero above negative mode
    rw [← packingExact]
    unfold cPack
    dsimp only
    rw [if_pos (show 2^64-1 < (mathematicalRound mag.toNat e negative mode).1 by omega)]
  · rw [if_neg above, cNormalizedRound_exact mag e negative mode zero (by omega), packingExact]

-- The status field's RC bits are offset 4 from its beginning. Vol. 1,
-- Figure 5-11 and Table 5-5 place the four fields thirteen bits apart.
def roundingMode (fpsr : Word) (sf : BitVec 2) (truncate : Bool) : BitVec 2 :=
  if truncate then 3 else fpsr.extractLsb' (10 + 13*sf.toNat) 2

theorem cFxMode_matches (fpsr : Word) (sf : BitVec 2) (truncate : Bool) :
    cFxMode fpsr sf truncate = roundingMode fpsr sf truncate := by
  cases truncate
  · have selected : sf &&& 3 = sf := by bv_decide
    simp only [cFxMode, roundingMode, Bool.false_eq_true, if_false, selected]
    apply BitVec.eq_of_getLsbD_eq
    intro i bound
    have small : i = 0 ∨ i = 1 := by omega
    rcases small with z | o <;> subst i <;>
      simp [BitVec.getLsbD_setWidth, BitVec.getLsbD_ushiftRight, BitVec.getLsbD_and,
        BitVec.getLsbD_extractLsb', Nat.add_assoc, Nat.add_comm, Nat.add_left_comm] <;>
      congr 1 <;> omega
  · rfl

abbrev Value := Register × Bool × Bool

def cFxNumericValue (source : Source) (fpsr : Word) (sf immediate : BitVec 2)
    (unsigned : Bool) : Option Value :=
  if cIsNaT source then some (cSpillResult (cSpill cNatRegister), false, false)
  else
    let raw := fill (cReadSpill source)
    let mode := cFxMode fpsr sf (cFxTruncate immediate)
    (cIntegerCore (significand raw) (exponent raw).toNat (sign raw == 1) unsigned mode).map
      fun (payload, inexact, away) => (cIntegerRegister payload, inexact, away)

def fxNumericValue (value : Register) (fpsr : Word) (sf : BitVec 2)
    (truncate unsigned : Bool) : Option Value :=
  if value = natVal then some (natVal, false, false)
  else
    let mode := roundingMode fpsr sf truncate
    (integerConversion (significand value) (exponent value).toNat (sign value == 1) unsigned mode).map
      fun (payload, inexact, away) => (integerRegister payload, inexact, away)

theorem fxNumericHelperExact (source : Source) (canonical : canonicalSource source)
    (fpsr : Word) (sf immediate : BitVec 2) (unsigned : Bool) :
    cFxNumericValue source fpsr sf immediate unsigned =
      fxNumericValue (sourceValue source) fpsr sf (immediate.getLsbD 1) unsigned := by
  simp only [cFxNumericValue, fxNumericValue, cIsNaT_matches _ canonical]
  split
  · rw [cSpillResult_matches, cNaT_matches, spillBits, fillSpill]
  · rw [cReadSpill_matches, fillSpill, cFxMode_matches, cIntegerCore_exact]
    simp only [cFxTruncate]
    cases integerConversion (significand (sourceValue source)) (exponent (sourceValue source)).toNat
      (sign (sourceValue source) == 1) unsigned
      (roundingMode fpsr sf (immediate.getLsbD 1)) with
    | none => rfl
    | some output =>
      obtain ⟨payload, inexact, away⟩ := output
      simp only [Option.map, cInteger_matches]

def cFxNumericWrite (read : BitVec 7 → Source) (state : FpWriteState) (dest src : BitVec 7)
    (fpsr : Word) (sf immediate : BitVec 2) (unsigned : Bool) :
    Option (FpWriteState × Bool × Bool) :=
  (cFxNumericValue (read src) fpsr sf immediate unsigned).map fun (reg, inexact, away) =>
    (cProjectedWrite state dest reg false 0 false, inexact, away)

theorem fxNumericWriteExact (read : BitVec 7 → Source) (state : FpWriteState) (dest src : BitVec 7)
    (fpsr : Word) (sf immediate : BitVec 2) (unsigned : Bool)
    (canonical : canonicalSource (read src)) (view : sourceValue (read src) = state.fr src)
    (writable : 1 < dest) :
    cFxNumericWrite read state dest src fpsr sf immediate unsigned =
      (fxNumericValue (state.fr src) fpsr sf (immediate.getLsbD 1) unsigned).map
        fun (reg, inexact, away) =>
          (⟨fun i => if i = dest then reg else state.fr i, markFpModified dest state.psr,
            state.live || decide (32 ≤ dest)⟩, inexact, away) := by
  unfold cFxNumericWrite
  rw [fxNumericHelperExact _ canonical, view]
  have valid : ¬ dest ≤ 1 := by bv_decide
  cases fxNumericValue (state.fr src) fpsr sf (immediate.getLsbD 1) unsigned with
  | none => rfl
  | some output =>
    obtain ⟨reg, inexact, away⟩ := output
    simp only [Option.map, cProjectedWrite, if_neg valid, Bool.false_eq_true, if_false, helperMark_matches]

open FullDecodeImplementation

def f10Wire (unsigned : Bool) : Word → Word → Word → BitVec 2 → FullDecodeSpec.Observation :=
  if unsigned then bundleFCVT_FXU else bundleFCVT_FX

def f10Encoding (unsigned : Bool) (low high : Word) (index : BitVec 2) : Prop :=
  FullDecodeSpec.aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.f10 false (some unsigned)) low high index

private theorem f10WireContract (unsigned : Bool) :
    FullDecodeSpec.BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.f10 false (some unsigned)) (f10Wire unsigned) := by
  cases unsigned
  · exact FCVT_FX_complete
  · exact FCVT_FXU_complete

structure FxOperands where
  dest : BitVec 7
  src : BitVec 7
  sf : BitVec 2
  immediate : BitVec 2
  qp : BitVec 6

def cFxOperands (wire : FullDecodeSpec.Observation) : FxOperands :=
  ⟨wire.extractLsb' 210 7, wire.extractLsb' 202 7, wire.extractLsb' 154 2, wire.extractLsb' 82 2, wire.extractLsb' 218 6⟩

def fxOperands (raw : FullDecodeSpec.Slot) : FxOperands :=
  ⟨raw.extractLsb' 6 7, raw.extractLsb' 13 7, raw.extractLsb' 34 2, raw.extractLsb' 27 2, raw.extractLsb' 0 6⟩

private theorem packedFxOperands (unit : BitVec 32) (raw : FullDecodeSpec.Slot) (ip : Word)
    (index other p1 p2 b1 b2 precision : BitVec 8) (update : BitVec 32)
    (byReg byImm acquire release unc clear checked : BitVec 1) (attributes : BitVec 4) :
    cFxOperands (1#1 ++ unit ++ raw.zeroExtend 64 ++ ip ++ index ++ (raw.extractLsb' 0 6).zeroExtend 8 ++
      (raw.extractLsb' 6 7).zeroExtend 8 ++ (raw.extractLsb' 13 7).zeroExtend 8 ++ other ++
      (p1 ++ p2 ++ b1 ++ b2 ++ (raw.extractLsb' 34 2).zeroExtend 8 ++ precision ++
        (raw.extractLsb' 27 2).zeroExtend 64 ++ 0#32 ++ update ++ 0#1 ++ byReg ++ byImm ++
        acquire ++ release ++ unc ++ clear ++ checked ++ attributes ++ 0#4 ++ 1#1 ++ 0#1)) =
      fxOperands raw := by
  simp only [cFxOperands, fxOperands, FxOperands.mk.injEq]
  bv_decide

private theorem f10RecordArgs (unsigned : Bool) (unit : FullDecodeSpec.UnitCode)
    (raw : FullDecodeSpec.Slot) (ip : Word) (index : BitVec 2) :
    cFxOperands (FullDecodeSpec.aRecord (.f10 false (some unsigned)) unit raw ip (index.zeroExtend 8)) =
      fxOperands raw := by
  let form := FullDecodeSpec.Form.f10 false (some unsigned)
  exact packedFxOperands (unit.zeroExtend 32) raw ip (index.zeroExtend 8)
    (FullDecodeSpec.aR3 form raw)
    (FullDecodeSpec.aPred form raw 6) (FullDecodeSpec.aPred form raw 27)
    (FullDecodeSpec.aBranchRegister form raw true) (FullDecodeSpec.aBranchRegister form raw false)
    (FullDecodeSpec.aFpPrecision form raw) (FullDecodeSpec.aPredUpdate form raw)
    (FullDecodeSpec.updateByRegister form raw) (FullDecodeSpec.updateByImmediate form raw)
    (FullDecodeSpec.memAcquire form raw) (FullDecodeSpec.memRelease form raw)
    (FullDecodeSpec.aUnc form raw) (FullDecodeSpec.aClearP2 form) (FullDecodeSpec.aCheckFp form raw)
    (FullDecodeSpec.fpLoadAttributes form raw)

theorem f10DecodeOperands (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (encoded : f10Encoding unsigned low high index) :
    cFxOperands (f10Wire unsigned low high ip index) =
      fxOperands (FullDecodeSpec.slotBits low high index) := by
  rw [(f10WireContract unsigned low high ip index).1]
  obtain ⟨valid, bounded, unit, fields⟩ := encoded
  simp only [FullDecodeSpec.aBundle, FullDecodeSpec.aOpcode,
    if_pos (And.intro valid bounded), if_pos (And.intro unit fields), f10RecordArgs]

def cFxBundleWrite (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word) :
    Option (FpWriteState × Bool × Bool) :=
  let op := cFxOperands (f10Wire unsigned low high ip index)
  cFxNumericWrite read state op.dest op.src fpsr op.sf op.immediate unsigned

theorem f10BundleNumericExact (unsigned : Bool) (low high ip : Word) (index : BitVec 2)
    (read : BitVec 7 → Source) (state : FpWriteState) (fpsr : Word)
    (encoded : f10Encoding unsigned low high index) :
    let op := fxOperands (FullDecodeSpec.slotBits low high index)
    canonicalSource (read op.src) →
    sourceValue (read op.src) = state.fr op.src →
    1 < op.dest →
    cFxBundleWrite unsigned low high ip index read state fpsr =
      (fxNumericValue (state.fr op.src) fpsr op.sf (op.immediate.getLsbD 1) unsigned).map
        fun (reg, inexact, away) =>
          (⟨fun i => if i = op.dest then reg else state.fr i, markFpModified op.dest state.psr,
            state.live || decide (32 ≤ op.dest)⟩, inexact, away) := by
  intro op canonical view writable
  unfold cFxBundleWrite
  rw [f10DecodeOperands unsigned low high ip index encoded]
  exact fxNumericWriteExact read state op.dest op.src fpsr op.sf op.immediate unsigned canonical view writable

end IA64.Floating.FixedRound
