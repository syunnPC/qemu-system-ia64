/- SPDX-License-Identifier: GPL-2.0-or-later -/
import Std.Tactic.BVDecide

namespace IA64.Floating.FusedNaN

structure Register where
  negative : Bool
  exponent : BitVec 17
  significand : BitVec 64
  deriving DecidableEq

def sourceUnsupported (r : Register) : Bool :=
  r.exponent == {special} && (r.significand &&& (1 <<< {integer})) == 0

def sourceNaN (r : Register) : Bool :=
  r.exponent == {special} && (r.significand &&& (1 <<< {integer})) != 0 &&
    r.significand != (1 <<< {integer})

def sourceSignaling (r : Register) : Bool :=
  sourceNaN r && (r.significand &&& (1 <<< {quiet})) == 0

def sourceSilence (r : Register) : Register :=
  ⟨r.negative, {special}, r.significand ||| (1 <<< {silence})⟩

def sourceInvalid (flags : BitVec 16) (request : Bool) : BitVec 16 :=
  if request then flags ||| {invalid} else flags

def sourceChoose (f2 f3 f4 : Register) : Option Register :=
  let candidate := if sourceNaN f4 then some f4 else none
  let candidate := if candidate.isNone && sourceNaN f2 then some f2 else candidate
  let candidate := if candidate.isNone && sourceNaN f3 then some f3 else candidate
  candidate.map sourceSilence

def sourceRequestInvalid (f2 f3 f4 : Register) : Bool :=
  sourceSignaling f4 || sourceSignaling f2 || sourceSignaling f3

-- Intel Itanium SDM 2.3, Vol. 1 §5.4.6, Table 5-1, and Figure 5-11. Encoded register
-- roles f4, f2, f3 are the rank order. Quieting changes only bit 62.
def architectedNaN (r : Register) : Bool :=
  r.exponent == 0x1ffff && r.significand.getLsbD 63 &&
    r.significand.truncate 63 != 0

def architectedUnsupported (r : Register) : Bool :=
  r.exponent == 0x1ffff && !r.significand.getLsbD 63

def architectedSignaling (r : Register) : Bool :=
  architectedNaN r && !r.significand.getLsbD 62

def architectedSilence (r : Register) : Register :=
  ⟨r.negative, r.exponent, r.significand ||| 0x4000000000000000⟩

def architectedChoose (f2 f3 f4 : Register) : Option Register :=
  ([f4, f2, f3].find? architectedNaN).map architectedSilence

def architectedRequestInvalid (f2 f3 f4 : Register) : Bool :=
  [f2, f3, f4].any architectedSignaling

theorem encodingClassification (r : Register) :
    sourceNaN r = architectedNaN r := by
  cases r
  unfold sourceNaN architectedNaN
  bv_decide

theorem unsupportedClassification (r : Register) :
    sourceUnsupported r = architectedUnsupported r := by
  cases r
  unfold sourceUnsupported architectedUnsupported
  bv_decide

theorem signalingClassification (r : Register) :
    sourceSignaling r = architectedSignaling r := by
  cases r
  unfold sourceSignaling sourceNaN architectedSignaling architectedNaN
  bv_decide

theorem quietPreservesPayload (r : Register) (nan : architectedNaN r = true) :
    sourceSilence r = architectedSilence r := by
  cases r with
  | mk negative exponent significand =>
    have exp : exponent = 0x1ffff := by
      unfold architectedNaN at nan
      bv_decide
    simp [sourceSilence, architectedSilence, exp]

theorem sourceNanPriority (f2 f3 f4 : Register) :
    sourceChoose f2 f3 f4 = architectedChoose f2 f3 f4 := by
  unfold sourceChoose architectedChoose
  simp only [encodingClassification, List.find?_cons]
  cases n4 : architectedNaN f4 <;> cases n2 : architectedNaN f2 <;>
    cases n3 : architectedNaN f3 <;>
    simp [n4, n2, n3, quietPreservesPayload, List.find?]

theorem sourceNanInvalid (f2 f3 f4 : Register) (flags : BitVec 16) :
    sourceInvalid flags (sourceRequestInvalid f2 f3 f4) =
      flags ||| (if architectedRequestInvalid f2 f3 f4 then 1 else 0) := by
  simp only [sourceRequestInvalid, signalingClassification, architectedRequestInvalid,
    List.any_cons, List.any_nil, Bool.or_false]
  generalize architectedSignaling f2 = a
  generalize architectedSignaling f3 = b
  generalize architectedSignaling f4 = c
  unfold sourceInvalid
  bv_decide

-- Select the common register path after the preceding NaTVal check. The
-- theorem covers its NaN scan for triples without unsupported encodings.
-- The flag result is the SoftFloat state before architectural trap handling.
theorem fusedNaNPropagation (f2 f3 f4 : Register) (flags : BitVec 16)
    (supported : (architectedUnsupported f2 || architectedUnsupported f3 ||
      architectedUnsupported f4)
      = false) :
    (if sourceUnsupported f2 || sourceUnsupported f3 || sourceUnsupported f4 then
      (none, sourceInvalid flags true)
    else (sourceChoose f2 f3 f4, sourceInvalid flags (sourceRequestInvalid f2 f3 f4))) =
      (architectedChoose f2 f3 f4,
        flags ||| (if architectedRequestInvalid f2 f3 f4 then 1 else 0)) := by
  simp [unsupportedClassification, supported, sourceNanPriority, sourceNanInvalid]

end IA64.Floating.FusedNaN
