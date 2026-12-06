/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64XmaPublication

inductive Ref where
  | fr (index : BitVec 7)
  | literal (value : Word)
  | scratch (slot : Nat)
  deriving DecidableEq

inductive Op where
  | move (dst src : Ref)
  | add (dst a b : Ref)
  | sub (dst a b : Ref)
  | lowMultiply (dst a b : Ref)
  | highMultiply (signed : Bool) (dst a b : Ref)
  | fullMultiply (signed : Bool) (lo hi a b : Ref)
  | highHelper (signed : Bool) (dst a b : Ref)
  | signShift (dst src : Ref)
  | bitAnd (dst a b : Ref)
  | setUnsignedLess (dst a b : Ref)
  | addWithCarryOut (dst a b : Ref)
  | addWithCarryIn (dst a b : Ref)
  deriving DecidableEq

structure Capabilities where
  signedWide : Bool
  unsignedWide : Bool
  signedHigh : Bool
  unsignedHigh : Bool
  carry : Bool

private def halfProduct (hi : Op) (lo a b : Ref) (site : Nat) : List Op :=
  let t := Ref.scratch site
  [.lowMultiply t a b, hi, .move lo t]

def cUnsigned (opt : Capabilities) (lo hi a b : Ref) (site : Nat) : List Op :=
  if opt.unsignedWide then [.fullMultiply false lo hi a b]
  else if opt.unsignedHigh then halfProduct (.highMultiply false hi a b) lo a b site
  else halfProduct (.highHelper false hi a b) lo a b site

def cSigned (opt : Capabilities) (lo hi a b : Ref) (site : Nat) : List Op :=
  if opt.signedWide then [.fullMultiply true lo hi a b]
  else if opt.signedHigh then halfProduct (.highMultiply true hi a b) lo a b site
  else if opt.unsignedWide || opt.unsignedHigh then
    let t0 := Ref.scratch site
    let t1 := Ref.scratch (site + 1)
    let t2 := Ref.scratch (site + 2)
    let t3 := Ref.scratch (site + 3)
    cUnsigned opt t0 t1 a b (site + 4) ++
      [.signShift t2 a, .signShift t3 b, .bitAnd t2 t2 b, .bitAnd t3 t3 a,
       .sub hi t1 t2, .sub hi hi t3, .move lo t0]
  else halfProduct (.highHelper true hi a b) lo a b site

private inductive MultiplyRoute where
  | wide | halves | helper | adjustUnsigned

private def unsignedRoute (opt : Capabilities) : MultiplyRoute :=
  match opt.unsignedWide, opt.unsignedHigh with
  | true, _ => .wide
  | false, true => .halves
  | false, false => .helper

private def signedRoute (opt : Capabilities) : MultiplyRoute :=
  match opt.signedWide, opt.signedHigh, unsignedRoute opt with
  | true, _, _ => .wide
  | false, true, _ => .halves
  | false, false, .wide | false, false, .halves => .adjustUnsigned
  | false, false, _ => .helper

def referenceUnsigned (opt : Capabilities) (lo hi a b : Ref) (site : Nat) : List Op :=
  let lowWord := Ref.scratch site
  match unsignedRoute opt with
  | .wide => [.fullMultiply false lo hi a b]
  | .halves => [.lowMultiply lowWord a b, .highMultiply false hi a b, .move lo lowWord]
  | _ => [.lowMultiply lowWord a b, .highHelper false hi a b, .move lo lowWord]

def referenceSigned (opt : Capabilities) (lo hi a b : Ref) (site : Nat) : List Op :=
  let lowWord := Ref.scratch site
  match signedRoute opt with
  | .wide => [.fullMultiply true lo hi a b]
  | .halves => [.lowMultiply lowWord a b, .highMultiply true hi a b, .move lo lowWord]
  | .helper => [.lowMultiply lowWord a b, .highHelper true hi a b, .move lo lowWord]
  | .adjustUnsigned =>
    let upper := Ref.scratch (site + 1)
    let signA := Ref.scratch (site + 2)
    let signB := Ref.scratch (site + 3)
    referenceUnsigned opt lowWord upper a b (site + 4) ++
      [.signShift signA a, .signShift signB b, .bitAnd signA signA b, .bitAnd signB signB a,
        .sub hi upper signA, .sub hi hi signB, .move lo lowWord]

theorem unsigned_matches (opt : Capabilities) (lo hi a b : Ref) (site : Nat) :
    cUnsigned opt lo hi a b site = referenceUnsigned opt lo hi a b site := by
  cases opt with
  | mk _ wide _ high _ => cases wide <;> cases high <;> rfl

theorem signed_matches (opt : Capabilities) (lo hi a b : Ref) (site : Nat) :
    cSigned opt lo hi a b site = referenceSigned opt lo hi a b site := by
  cases opt with
  | mk signed wide high unsigned _ =>
    cases signed <;> cases wide <;> cases high <;> cases unsigned <;> rfl

def cAccumulate (opt : Capabilities) (lo hi a : Ref) (site : Nat) : List Op :=
  let sum := Ref.scratch site
  if opt.carry then [.addWithCarryOut sum lo a, .addWithCarryIn hi hi (.literal 0), .move lo sum]
  else
    let carry := Ref.scratch (site + 1)
    [.add sum lo a, .setUnsignedLess carry sum lo, .add hi hi (.literal 0), .add hi hi carry, .move lo sum]

def referenceAccumulate (opt : Capabilities) (lo hi a : Ref) (site : Nat) : List Op :=
  let result := Ref.scratch site
  let overflow := Ref.scratch (site + 1)
  let add := if opt.carry then [.addWithCarryOut result lo a, .addWithCarryIn hi hi (.literal 0)]
    else [.add result lo a, .setUnsignedLess overflow result lo, .add hi hi (.literal 0), .add hi hi overflow]
  add ++ [.move lo result]

theorem accumulate_matches (opt : Capabilities) (lo hi a : Ref) (site : Nat) :
    cAccumulate opt lo hi a site = referenceAccumulate opt lo hi a site := by
  cases hold : opt.carry <;> simp [hold, cAccumulate, referenceAccumulate]

end IA64XmaPublication
