/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.MinMax

private def cSpecial (fp : Register) : Bool := decide (exponent fp = 0x1ffff)
private def cIntegerBit (fp : Register) : Bool :=
  decide (significand fp &&& (1 <<< 63 : Word) ≠ 0)
private def cZero (fp : Register) : Bool := decide (significand fp = 0) && !cSpecial fp
private def cInfinity (fp : Register) : Bool :=
  cSpecial fp && decide (significand fp = (1 <<< 63 : Word))
private def cNan (fp : Register) : Bool :=
  cSpecial fp && decide (significand fp ≠ (1 <<< 63 : Word))
private def cUnsupported (fp : Register) : Bool := cSpecial fp && !cIntegerBit fp
private def cSupportedNan (fp : Register) : Bool := cIntegerBit fp && cNan fp
private def cSnan (fp : Register) : Bool :=
  cSupportedNan fp && decide (significand fp &&& (1 <<< 62 : Word) = 0)
private def cUnnormal (fp : Register) : Bool :=
  !cSpecial fp && ((decide (exponent fp = 0) && decide (significand fp ≠ 0)) ||
    (decide (exponent fp ≠ 0) && !cIntegerBit fp))

private def cShift (m : Word) : Nat := 63 - m.toNat.log2

private def cExp (fp : Register) : Nat :=
  if decide (exponent fp = 0) then 0xc001 else (exponent fp).toNat

-- Bias both signed C comparison keys by 63, so Nat subtraction is exact.
private def cKey (fp : Register) : Nat :=
  cExp fp + 63 - cShift (significand fp)

private def cNormalized (fp : Register) : Word :=
  significand fp <<< cShift (significand fp)

private def cMagLT (a b : Register) : Prop :=
  if cInfinity a then False
  else if cInfinity b then True
  else if significand a = 0 then significand b ≠ 0
  else if significand b = 0 then False
  else if cKey a ≠ cKey b then cKey a < cKey b
  else cNormalized a < cNormalized b

private instance (a b : Register) : Decidable (cMagLT a b) := by
  unfold cMagLT
  infer_instance

private def cMagnitude (a b : Register) : Ordering :=
  if cMagLT a b then .lt else if cMagLT b a then .gt else .eq

private def cCompare (abs : Bool) (a b : Register) : Option Ordering :=
  if cNan a || cNan b then none
  else if abs || (cZero a && cZero b) then some (cMagnitude a b)
  else if sign a != sign b then some (if sign a == 1 then .lt else .gt)
  else some (if sign a == 1 then (cMagnitude a b).swap else cMagnitude a b)

private def cTakeLeft (max abs : Bool) (a b : Register) : Bool :=
  cCompare abs a b == some (if max then .gt else .lt)

private def cCompareFault (a b : Register) : Option Fault :=
  if cUnsupported a || cUnsupported b || cSnan a || cSnan b || cNan a || cNan b
  then some .invalid
  else if cUnnormal a || cUnnormal b then some .denormal
  else none

private def cRaw (src : Source) : Register :=
  let bits := cReadSpill src
  bits.extractLsb' 81 1 ++
    (bits.extractLsb' 80 1 ++ bits.extractLsb' 64 16) ++ bits.extractLsb' 0 64

-- Sign mode 1 leaves all raw fields untouched.
private def cCopy (src : Source) : Register :=
  match src with
  | .nat => cSpillResult (cSpill cNatRegister)
  | .zero => cLoad64 cFixedZero
  | .one => cLoad64 cFixedOne
  | .binary raw => cLoad64 raw
  | .integer sig => cIntegerRegister sig
  | .extended fp => cSpillResult (cSpill fp)

private def cWrite (s : State) (dest : BitVec 7) (result : Register) : State :=
  let written := cProjectedWrite ⟨s.fr, s.psr, false⟩ dest result false 0 false
  ⟨written.fr, written.psr, s.fpsr⟩

private def cRestore (before after : State) (dest : BitVec 7) : State :=
  let modified : Word := (1 <<< 4) ||| (1 <<< 5)
  {after with fr := fun index => if index = dest then before.fr index else after.fr index
              psr := (after.psr &&& ~~~modified) ||| (before.psr &&& modified)}

private def cMask (fpsr : Word) (sf : BitVec 2) : Word :=
  let controls := (fpsr >>> (6 + sf.toNat * 13)) &&& 0x7f
  if controls &&& 64 ≠ 0 then 0x3f else fpsr &&& 0x3f

private def cFaultBits (fault : Fault) : Word :=
  match fault with
  | .invalid => 1
  | .denormal => 2

private def cMasked (fpsr : Word) (sf : BitVec 2) (fault : Fault) : Prop :=
  cFaultBits fault &&& ~~~cMask fpsr sf = 0

private instance (fpsr : Word) (sf : BitVec 2) (f : Fault) : Decidable (cMasked fpsr sf f) := by
  unfold cMasked
  infer_instance

private def cEndRestore (s result : State) (dest : BitVec 7) (sf : BitVec 2) : State :=
  if (~~~cMask s.fpsr sf &&& 0x3f) &&& 0x7 ≠ 0 then cRestore s result dest else result

private def cDInput (a b : Register) : Bool :=
  if cUnsupported a || cUnsupported b || cSupportedNan a || cSupportedNan b then false
  else cUnnormal a || cUnnormal b

private def cEarlyD (fpsr : Word) (sf : BitVec 2) (a b : Register) : Bool :=
  cDInput a b && decide (¬ cMasked fpsr sf .denormal)

-- The wrapper starts with cleared SoftFloat flags. D may fault at the precheck.
-- V is raised by comparison, and the end wrapper restores the write on a fault.
def implementation (form : Form) (s : State) (dest : BitVec 7) (a b : Source)
    (context : BitVec 32) : Option Fault × State :=
  let (max, abs) := cMode form
  let sf := context.extractLsb' 0 2
  if cIsNaT a ∨ cIsNaT b then (none, cWrite s dest (cCopy .nat))
  else
    let left := cRaw a
    let right := cRaw b
    if cEarlyD s.fpsr sf left right then (some .denormal, s)
    else
      let result := cWrite s dest (cCopy (if cTakeLeft max abs left right then a else b))
      match cCompareFault left right with
      | none => (none, result)
      | some fault =>
        if cMasked s.fpsr sf fault then
          (none, {result with fpsr := s.fpsr ||| (cFaultBits fault <<< (6 + sf.toNat * 13 + 7))})
        else (some fault, cEndRestore s result dest sf)

end IA64.Floating.MinMax
