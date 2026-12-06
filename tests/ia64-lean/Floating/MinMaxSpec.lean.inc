/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.MinMax

inductive Form where
  | fmin | fmax | famin | famax

inductive Fault where
  | invalid | denormal
  deriving DecidableEq

-- SDM Vol. 1 §§5.1.2, 5.4.1.2, 6.3.6.2 and Vol. 3 F8
-- (pp. 3:57–58, 3:79, 3:82), fcmp.lt and fp_reg_read.
def effectiveExponent (e : Nat) : Nat := if e = 0 then 0xc001 else e

-- Finite magnitude in common units of 2^(-65535-63).
def finiteMagnitude (fp : Register) : Nat :=
  (significand fp).toNat * 2 ^ effectiveExponent (exponent fp).toNat

def infinity (fp : Register) : Bool := decide (classify fp = .infinity)

-- The total comparison model includes unsupported encodings. The SDM
-- contract below restricts successful comparisons to supported values.
def unordered (fp : Register) : Bool :=
  match classify fp with
  | .quietNaN | .signalingNaN | .unsupported => true
  | _ => false

def unnormal (fp : Register) : Bool := decide (classify fp = .unnormalized)

def magLT (a b : Register) : Prop :=
  ¬ infinity a ∧ (infinity b ∨ finiteMagnitude a < finiteMagnitude b)

instance (a b : Register) : Decidable (magLT a b) := by unfold magLT; infer_instance

def negative (fp : Register) : Bool := sign fp == 1

def signedLT (a b : Register) : Prop :=
  if negative a = negative b then
    if negative a then magLT b a else magLT a b
  else if negative a then infinity a ∨ significand a ≠ 0 ∨ significand b ≠ 0 ∨ infinity b
  else False

instance (a b : Register) : Decidable (signedLT a b) := by unfold signedLT; infer_instance

def lessThan (abs : Bool) (a b : Register) : Prop :=
  ¬ unordered a ∧ ¬ unordered b ∧ (if abs then magLT a b else signedLT a b)

instance (abs : Bool) (a b : Register) : Decidable (lessThan abs a b) := by
  unfold lessThan
  infer_instance

def select (form : Form) (a b : Register) : Register :=
  match form with
  | .fmin => if lessThan false a b then a else b
  | .fmax => if lessThan false b a then a else b
  | .famin => if lessThan true a b then a else b
  | .famax => if lessThan true b a then a else b

def exception (a b : Register) : Option Fault :=
  if unordered a || unordered b then some .invalid
  else if unnormal a || unnormal b then some .denormal
  else none

-- Vol. 1 Tables 5-3 and 5-4. TD is reserved in sf0.
def flagIndex (sf : BitVec 2) (fault : Fault) : Nat :=
  13 + 13 * sf.toNat + (if fault = .invalid then 0 else 1)

def masked (fpsr : Word) (sf : BitVec 2) (fault : Fault) : Bool :=
  (sf != 0 && fpsr.getLsbD (12 + 13 * sf.toNat)) ||
    fpsr.getLsbD (if fault = .invalid then 0 else 1)

structure State where
  fr : BitVec 7 → Register
  psr : Word
  fpsr : Word

def write (s : State) (dest : BitVec 7) (result : Register) : State :=
  {s with fr := fun index => if index = dest then result else s.fr index
          psr := markFpModified dest s.psr}

def execute (form : Form) (s : State) (dest : BitVec 7) (a b : Register)
    (sf : BitVec 2) : Option Fault × State :=
  if a = natVal ∨ b = natVal then (none, write s dest natVal)
  else match exception a b with
  | none => (none, write s dest (select form a b))
  | some fault =>
    if masked s.fpsr sf fault then
      (none, write {s with fpsr := s.fpsr ||| ((1 : Word) <<< flagIndex sf fault)} dest
        (select form a b))
    else (some fault, s)

-- The ordered/unordered selection rule applies to supported encodings.
-- NaTVal and unmasked Invalid terminate before selection.
def selectionDefined (s : State) (a b : Register) (sf : BitVec 2) : Prop :=
  a = natVal ∨ b = natVal ∨ masked s.fpsr sf .invalid = false ∨
    (classify a ≠ .unsupported ∧ classify b ≠ .unsupported)

instance (s : State) (a b : Register) (sf : BitVec 2) : Decidable (selectionDefined s a b sf) := by
  unfold selectionDefined
  infer_instance

def sdmStep (form : Form) (s : State) (dest : BitVec 7) (a b : Register)
    (sf : BitVec 2) : Option (Option Fault × State) :=
  if selectionDefined s a b sf then some (execute form s dest a b sf) else none

end IA64.Floating.MinMax
