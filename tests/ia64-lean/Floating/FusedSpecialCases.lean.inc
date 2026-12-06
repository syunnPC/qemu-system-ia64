/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.FiniteAccumulator

open FiniteRounding

-- This route begins after the operands have been formatted for the finite
-- register fallback. With top bit 255 set, wide_clz reads a nonzero top word
-- whose clz64 is zero. wide_shift_left returns the same two limbs at shift 0.
def sourceAlreadyNormalized (placed : BitVec 256 × BitVec 32) :
    BitVec 32 × BitVec 64 × BitVec 64 × Bool :=
  (placed.2, sourceExtractNormalized ((placed.1 >>> 128).truncate 128)
    (placed.1.truncate 128) false)

-- The numerical delivery model is used only when the production result
-- remains inside the configured exponent range, including any rounding carry.
-- The exponent arguments are biased register-scale operand exponents.
def sourceZeroAddendDelivery (bits : Nat) (x y : BitVec 64) (ex ey : BitVec 32)
    (negativeX negativeY negateProduct : Bool) (mode : BitVec 2) : Bool × Delivery :=
  let raw := sourceAlreadyNormalized
    (sourceProductPlacement (sourceProduct x y) (sourcePreliminaryExponent ex ey))
  let negative := sourceProductSign negativeX negativeY negateProduct
  (negative, sourceDelivery bits (raw.1.truncate 17)
    (sourceRound (64 - bits) raw.2.1 raw.2.2.1 raw.2.2.2 negative mode))

-- Exact unsigned product and the binary point specified by the normalized
-- inputs. Signs are independent of the magnitude operation.
def zeroAddendSpecification (bits : Nat) (x y : BitVec 64) (ex ey : BitVec 32)
    (negativeX negativeY negateProduct : Bool) (mode : BitVec 2) : Bool × Delivery :=
  let product := BitVec.ofNat 128 (x.toNat * y.toNat)
  let aboveTwo := (1 : BitVec 128) <<< 127 ≤ product
  let fraction := if aboveTwo then product else product <<< 1
  let exponent := ex + ey - 65535 + if aboveTwo then 1 else 0
  let negative := (negativeX != negativeY) != negateProduct
  (negative, specificationDelivery bits (exponent.truncate 17)
    (specification bits ((fraction >>> 64).truncate 64) (fraction.truncate 64)
      false negative mode))

theorem exactProductEncoding (x y : BitVec 64) :
    sourceProduct x y = BitVec.ofNat 128 (x.toNat * y.toNat) := by
  rw [← exactSignificandProduct]
  simp

theorem zeroAddendSourceRaw (x y : BitVec 64) (ex ey : BitVec 32)
    (xNormal : x.getLsbD 63 = true) (yNormal : y.getLsbD 63 = true) :
    let placed := sourceProductPlacement (sourceProduct x y) (sourcePreliminaryExponent ex ey)
    let product := BitVec.ofNat 128 (x.toNat * y.toNat)
    let aboveTwo := (1 : BitVec 128) <<< 127 ≤ product
    let fraction := if aboveTwo then product else product <<< 1
    placed.1.getLsbD 255 = true ∧
      sourceAlreadyNormalized placed =
        (ex + ey - 65535 + if aboveTwo then 1 else 0, (fraction >>> 64).truncate 64,
          fraction.truncate 64, false) := by
  dsimp only
  refine ⟨normalizedProductPlacement x y _ xNormal yNormal, ?_⟩
  rw [exactProductEncoding]
  generalize BitVec.ofNat 128 (x.toNat * y.toNat) = p
  apply Prod.ext
  · simp only [sourceAlreadyNormalized, sourceProductPlacement, sourcePreliminaryExponent,
               sourceBias]
    bv_decide
  · apply Prod.ext
    · simp only [sourceAlreadyNormalized, sourceProductPlacement, sourceExtractNormalized]
      bv_decide
    · apply Prod.ext <;>
        simp only [sourceAlreadyNormalized, sourceProductPlacement, sourceExtractNormalized] <;>
        bv_decide

theorem zeroAddendDelivery (bits : Nat) (supported : bits = 24 ∨ bits = 53 ∨ bits = 64)
    (x y : BitVec 64) (ex ey : BitVec 32) (negativeX negativeY negateProduct : Bool)
    (mode : BitVec 2) (xNormal : x.getLsbD 63 = true) (yNormal : y.getLsbD 63 = true) :
    sourceZeroAddendDelivery bits x y ex ey negativeX negativeY negateProduct mode =
      zeroAddendSpecification bits x y ex ey negativeX negativeY negateProduct mode := by
  obtain ⟨_, raw⟩ := zeroAddendSourceRaw x y ex ey xNormal yNormal
  have sign : sourceProductSign negativeX negativeY negateProduct =
      ((negativeX != negativeY) != negateProduct) := by
    cases negativeX <;> cases negativeY <;> cases negateProduct <;> rfl
  unfold sourceZeroAddendDelivery zeroAddendSpecification
  dsimp only
  rw [raw, sign]
  rcases supported with rfl | rfl | rfl
  · rw [show 64 - 24 = 40 by decide, delivery24]
  · rw [show 64 - 53 = 11 by decide, delivery53]
  · rw [show 64 - 64 = 0 by decide, delivery64]

theorem cancellationGate (p q : BitVec 256) (pExp qExp : BitVec 32) :
    sourceCancellationTest p q pExp qExp = true ↔ p = q ∧ pExp = qExp := by
  unfold sourceCancellationTest
  bv_decide

-- For equal normalized magnitudes with opposite signs, signed dyadic addition
-- yields zero. IEEE/Itanium choose negative zero only for rounding down.
theorem exactCancellation (p q : BitVec 256) (pExp qExp : BitVec 32)
    (mode : BitVec 2) (pNegative qNegative : Bool) (opp : pNegative ≠ qNegative)
    (matched : sourceCancellationTest p q pExp qExp = true) :
    ((if pNegative then -(Int.ofNat p.toNat) else Int.ofNat p.toNat) +
      (if qNegative then -(Int.ofNat q.toNat) else Int.ofNat q.toNat)) = 0 ∧
      sourceDeliverExactZero mode = (decide (mode.toNat = 1), 0, 0, 0, false) := by
  obtain ⟨rfl, _⟩ := (cancellationGate p q pExp qExp).mp matched
  constructor
  · cases pNegative <;> cases qNegative <;> simp_all <;> omega
  · apply Prod.ext
    · unfold sourceDeliverExactZero
      decide +revert
    · rfl

-- The direct subtraction 1 × 1 − 1 meets the source's equality gate.
theorem unitProductCancellationGate :
    let unit : BitVec 64 := 1 <<< 63
    let exponent : BitVec 32 := 65535
    let placed := sourceProductPlacement (sourceProduct unit unit)
      (sourcePreliminaryExponent exponent exponent)
    sourceCancellationTest placed.1 (sourceAddendPlacement unit) placed.2 exponent = true := by
  decide

end IA64.Floating.FiniteAccumulator
