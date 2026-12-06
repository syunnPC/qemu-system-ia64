/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.FiniteRounding

abbrev Rounded := BitVec 128 × Bool × Bool
abbrev Delivery := BitVec 17 × BitVec 64 × BitVec 6 × Bool

def directed (negative : Bool) (mode : BitVec 2) : Bool :=
  (mode == 1 && negative) || (mode == 2 && !negative)

-- Intel SDM 2.3, vol. 1 Tables 5-5 and 5-6, and Figure 5-12.
-- The exact magnitude is mantissa:nextBits followed by a positive tail smaller
-- than one unit of nextBits (when more is set).
def specification (bits : Nat) (mant nextBits : BitVec 64)
    (more negative : Bool) (mode : BitVec 2) : Rounded :=
  let exact := mant ++ nextBits
  let dropped := 128 - bits
  let retained := exact >>> dropped
  let remainder := exact &&& ((1 <<< dropped) - 1)
  let midpoint : BitVec 128 := 1 <<< (dropped - 1)
  let inexact := remainder != 0 || more
  let away :=
    if mode == 0 then midpoint < remainder ||
      (remainder == midpoint && (more || retained.getLsbD 0))
    else inexact && directed negative mode
  (retained + if away then 1 else 0, inexact, away)

def specificationDelivery (bits : Nat) (exponent : BitVec 17)
    (rounded : Rounded) : Delivery :=
  let overflow := rounded.1.getLsbD bits
  let mant := if overflow then (1 <<< 63 : BitVec 64)
              else rounded.1.truncate 64 <<< (64 - bits)
  let currentInexact := if rounded.2.1 then (0b100000 : BitVec 6) else 0
  (exponent + if overflow then 1 else 0, mant, currentInexact, rounded.2.2)

end IA64.Floating.FiniteRounding
