/- SPDX-License-Identifier: GPL-2.0-or-later -/
import Std.Tactic.BVDecide

namespace IA64Suppression

structure SuppressionState where
  psr : BitVec 64
  snapshot : BitVec 64
  inFlight : Bool
  deferred : Bool

structure SuppressionResult where
  state : SuppressionState
  needsFlush : Bool
  swapBanks : Bool
  notifyInterrupt : Bool

-- SOURCE

-- Vol. 2 §5.3, step 7, and PSR bit definitions. A completed instruction
-- consumes suppression bits that were set at its start.
def suppressionMask : BitVec 64 :=
  (1#64 <<< 37#64) ||| (1#64 <<< 38#64) ||| (1#64 <<< 39#64) |||
    (1#64 <<< 43#64) ||| (1#64 <<< 45#64)

def clearSuppression (x : SuppressionState) : SuppressionResult :=
  let captured := x.snapshot &&& suppressionMask
  let cleared := x.psr &&& ~~~captured
  let deferred :=
    if x.psr != cleared && (!x.psr.getLsbD 14 || x.psr.getLsbD 34) then false
    else x.deferred
  ⟨⟨cleared, 0, x.inFlight, deferred⟩, x.snapshot.getLsbD 38 || x.snapshot.getLsbD 45,
    false, false⟩

theorem clearMatches (x : SuppressionState) : cClear x = clearSuppression x := by
  cases x with
  | mk psr snapshot inFlight deferred =>
    simp only [cClear, clearSuppression, suppressionMask]
    split <;> simp [cSetPsr] <;> bv_decide

end IA64Suppression
