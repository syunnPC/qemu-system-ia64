/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating

def integerSignValue (negative : Bool) (magnitude : Nat) : Int :=
  if negative then -(Int.ofNat magnitude) else Int.ofNat magnitude

-- The exact rational represented by the register has denominator 2^(65598-e).
-- All defined nonzero FCVT.XF results have an exponent in [65535, 65598].
def fixedExtendedExact (input : Word) (result : Register) : Prop :=
  if input = 0 then result = 0 else
    65535 ≤ (exponent result).toNat ∧ (exponent result).toNat ≤ 65598 ∧
    2^63 ≤ (significand result).toNat ∧
    integerSignValue (sign result == 1) (significand result).toNat =
      input.toInt * Int.ofNat (2^(65598 - (exponent result).toNat))

private theorem fixedFields (neg : Bool) (e : BitVec 17) (s : Word) :
    (sign (BitVec.ofBool neg ++ e ++ s) == 1) = neg ∧
      exponent (BitVec.ofBool neg ++ e ++ s) = e ∧
      significand (BitVec.ofBool neg ++ e ++ s) = s := by
  simp only [sign, exponent, significand]
  bv_decide

theorem cFixedExtended_exact (input : Word) : fixedExtendedExact input (cFixedExtended input) := by
  by_cases zero : input = 0
  · simp [fixedExtendedExact, cFixedExtended, zero]
  have signed : integerSignValue input.msb
      (if input.msb then -input else input).toNat = input.toInt := by
    cases negative : input.msb
    · simpa [integerSignValue, negative] using (BitVec.toInt_eq_toNat_of_msb negative).symm
    · simpa [integerSignValue, negative] using (BitVec.toInt_eq_neg_toNat_neg_of_msb_true negative).symm
  let magnitude := if input.msb then -input else input
  have nonzero : magnitude ≠ 0 := by
    intro h
    have output := signed
    change integerSignValue input.msb magnitude.toNat = input.toInt at output
    rw [h] at output
    apply zero
    apply BitVec.eq_of_toInt_eq
    simpa [integerSignValue] using output.symm
  have nz : magnitude.toNat ≠ 0 := by
    intro h
    apply nonzero
    exact BitVec.eq_of_toNat_eq h
  let shift := 63 - magnitude.toNat.log2
  have leading : cLeadingZeros magnitude = shift := if_neg nonzero
  have logBound : magnitude.toNat.log2 < 64 := (Nat.log2_lt nz).mpr magnitude.isLt
  have places : magnitude.toNat.log2 + shift = 63 := by omega
  have up : magnitude.toNat * 2^shift < 2^64 := by
    have h := Nat.mul_lt_mul_of_pos_right (Nat.lt_log2_self (n := magnitude.toNat))
      (Nat.two_pow_pos shift)
    rw [← Nat.pow_add, show magnitude.toNat.log2 + 1 + shift = 64 by omega] at h
    exact h
  have down : 2^63 ≤ magnitude.toNat * 2^shift := by
    have h := Nat.mul_le_mul_right (2^shift) (Nat.log2_self_le nz)
    rw [← Nat.pow_add, places] at h
    exact h
  have noWrap : (magnitude <<< shift).toNat = magnitude.toNat * 2^shift := by
    rw [BitVec.toNat_shiftLeft, Nat.shiftLeft_eq, Nat.mod_eq_of_lt up]
  obtain ⟨signBit, exp, sig⟩ := fixedFields input.msb (BitVec.ofNat 17 (65598 - shift))
    (magnitude <<< shift)
  have expNat : (BitVec.ofNat 17 (65598 - shift)).toNat = 65598 - shift := by
    rw [BitVec.toNat_ofNat, Nat.mod_eq_of_lt (by omega)]
  simp only [fixedExtendedExact, cFixedExtended, zero, if_false]
  change _ ∧ _ ∧ _ ∧ _
  rw [leading, signBit, exp, expNat, sig, noWrap]
  have limit : shift ≤ 63 := Nat.sub_le _ _
  refine ⟨by omega, by omega, down, ?_⟩
  rw [show 65598 - (65598 - shift) = shift by omega, ← signed]
  change integerSignValue input.msb (magnitude.toNat * 2^shift) =
    integerSignValue input.msb magnitude.toNat * Int.ofNat (2^shift)
  cases input.msb <;> simp [integerSignValue, Int.natCast_mul, Int.neg_mul]


def cFixedExtendedValue (src : Source) : Register :=
  if cIsNaT src then cSpillResult (cSpill cNatRegister)
  else sourceValue (cWriteCache (cFixedExtended (cHelperSig src)))

def cFixedExtendedWrite (read : BitVec 7 → Source) (s : FpWriteState)
    (dest src : BitVec 7) : FpWriteState :=
  let (writeReg, readReg) := cFixedExtendedHelperArgs dest src
  cProjectedWrite s writeReg (cFixedExtendedValue (read readReg)) false 0 false

def fixedExtendedResult (input result : Register) : Prop :=
  if input = natVal then result = natVal else fixedExtendedExact (significand input) result

theorem fcvtXfHelperExact (src : Source) (canonical : canonicalSource src) :
    fixedExtendedResult (sourceValue src) (cFixedExtendedValue src) := by
  simp only [fixedExtendedResult, cFixedExtendedValue, cIsNaT_matches _ canonical]
  split
  · rw [cSpillResult_matches, cNaT_matches, spillBits, fillSpill]
  · rw [cWriteCache_matches, cHelperSig_matches]
    exact cFixedExtended_exact _

theorem fcvtXfWrite (read : BitVec 7 → Source) (s : FpWriteState) (dest src : BitVec 7)
    (canonical : canonicalSource (read src)) (views : sourceValue (read src) = s.fr src)
    (writable : 1 < dest) :
    let result := cFixedExtendedWrite read s dest src
    fixedExtendedResult (s.fr src) (result.fr dest) ∧
    (∀ index, index ≠ dest → result.fr index = s.fr index) ∧
    result.psr = markFpModified dest s.psr ∧
    result.live = (s.live || decide (32 ≤ dest)) := by
  have valid : ¬ dest ≤ 1 := by bv_decide
  dsimp only [cFixedExtendedWrite, cFixedExtendedHelperArgs, cProjectedWrite]
  rw [if_neg valid, helperMark_matches]
  refine ⟨?_, ?_, rfl, rfl⟩
  · simpa only [if_pos rfl, views] using fcvtXfHelperExact (read src) canonical
  · intro index unchanged
    exact if_neg unchanged


open FullDecodeImplementation

def f11Encoding (low high : Word) (index : BitVec 2) : Prop :=
  FullDecodeSpec.aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit .f11 low high index

def cFixedExtendedDecodedArgs (wire : FullDecodeSpec.Observation) : BitVec 7 × BitVec 7 :=
  (wire.extractLsb' 210 7, wire.extractLsb' 202 7)

private theorem decodedRegFields (unit : BitVec 32) (bits : BitVec 64) (ip : Word) (index qp : BitVec 8)
    (dest src : BitVec 7) (other : BitVec 8) (tail : BitVec 194) :
    cFixedExtendedDecodedArgs
      (1#1 ++ unit ++ bits ++ ip ++ index ++ qp ++ dest.zeroExtend 8 ++ src.zeroExtend 8 ++ other ++ tail) =
        (dest, src) := by
  simp only [cFixedExtendedDecodedArgs, Prod.mk.injEq]
  bv_decide

private theorem f11RecordArgs (unit : FullDecodeSpec.UnitCode) (raw : FullDecodeSpec.Slot)
    (ip : Word) (index : BitVec 2) :
    cFixedExtendedDecodedArgs (FullDecodeSpec.aRecord .f11 unit raw ip (index.zeroExtend 8)) =
      (raw.extractLsb' 6 7, raw.extractLsb' 13 7) := by
  have fields := decodedRegFields (unit.zeroExtend 32) (raw.zeroExtend 64) ip
    (index.zeroExtend 8) (FullDecodeSpec.aQualifier .f11 raw)
    (raw.extractLsb' 6 7) (raw.extractLsb' 13 7)
    (FullDecodeSpec.aR3 .f11 raw) (FullDecodeSpec.aRecordTail .f11 raw)
  exact fields

theorem fcvtXfDecodedArgs (low high ip : Word) (index : BitVec 2)
    (encoded : f11Encoding low high index) :
    let raw := FullDecodeSpec.slotBits low high index
    cFixedExtendedDecodedArgs (bundleFCVT_XF low high ip index) =
      (raw.extractLsb' 6 7, raw.extractLsb' 13 7) := by
  rw [(FCVT_XF_complete low high ip index).1]
  obtain ⟨valid, bounded, unit, fields⟩ := encoded
  simp only [FullDecodeSpec.aBundle, FullDecodeSpec.aOpcode,
    if_pos (And.intro valid bounded), if_pos (And.intro unit fields), f11RecordArgs]

def cFixedExtendedBundleWrite (low high ip : Word) (index : BitVec 2)
    (read : BitVec 7 → Source) (state : FpWriteState) : FpWriteState :=
  let operands := cFixedExtendedDecodedArgs (bundleFCVT_XF low high ip index)
  cFixedExtendedWrite read state operands.1 operands.2

theorem fcvtXfBundleExact (low high ip : Word) (index : BitVec 2)
    (read : BitVec 7 → Source) (state : FpWriteState) (encoded : f11Encoding low high index) :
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
    result.live = (state.live || decide (32 ≤ dest)) := by
  intro raw dest src canonical views writable
  unfold cFixedExtendedBundleWrite
  rw [fcvtXfDecodedArgs low high ip index encoded]
  exact fcvtXfWrite read state dest src canonical views writable

end IA64.Floating
