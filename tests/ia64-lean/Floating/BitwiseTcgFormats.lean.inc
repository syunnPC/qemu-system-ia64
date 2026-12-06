/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpBitwise

abbrev Word := BitVec 64
abbrev Register := BitVec 7

inductive Encoding where
  | unknown | binary | significand | nat
  deriving DecidableEq

inductive PackedTag where
  | nat | sig | extended | integerOrigin
  deriving DecidableEq

inductive Value where
  | literal (word : Word)
  | register (reg : Register)
  | gr (reg : Register)
  | grNat (word : Nat)
  | tag (kind : PackedTag) (word : Nat)
  | scratch (site : Nat)
  | psr
  deriving DecidableEq

inductive Primitive where
  | move (dst src : Value)
  | band (dst a b : Value)
  | andc (dst a b : Value)
  | bnot (dst src : Value)
  | xor (dst a b : Value)
  | or (dst a b : Value)
  | shli (dst src : Value) (count : Nat)
  | shri (dst src : Value) (count : Nat)
  | andi (dst src : Value) (mask : Word)
  | ori (dst src : Value) (mask : Word)
  | xori (dst src : Value) (mask : Word)
  | signShift (dst src : Value) (count : Nat)
  | signExtract31 (dst src : Value)
  | unsigned32 (dst src : Value)
  | depositHigh32 (dst base src : Value)
  | isNonzero (dst src : Value)
  | selectNonzero (dst test yes no : Value)
  | storeIntegerOrigin (reg : Register) (src : Value)
  | setRotatingLive
  deriving DecidableEq

structure Cache where
  format : Register → Encoding
  written : BitVec 2
  rotationLive : Bool

def cBitLocation (r : Register) : Nat × Nat := (r.toNat / 64, r.toNat % 64)

def referenceBitLocation (r : Register) : Nat × Nat :=
  (if r.getLsbD 6 then 1 else 0, (r.extractLsb' 0 6).toNat)

theorem location_matches (r : Register) : cBitLocation r = referenceBitLocation r := by
  have bounded : r.toNat < 128 := r.isLt
  unfold cBitLocation referenceBitLocation
  congr 1
  · simp only [BitVec.getLsbD, Nat.testBit_to_div_mod, decide_eq_true_eq]
    split <;> omega

private def bitRead (tag : PackedTag) (word bit site : Nat) : List Primitive :=
  [.shri (.scratch site) (.tag tag word) bit, .andi (.scratch site) (.scratch site) 1]

def cSpecial (cache : Cache) (r : Register) (site : Nat) : List Primitive × Value :=
  let (word, bit) := cBitLocation r
  if r ≤ 1 then ([], .literal 0)
  else if cache.format r != .unknown then
    ([], .literal (if cache.format r = .nat then 1 else 0))
  else
    let special := Value.scratch site
    let orphan := Value.scratch (site + 1)
    ([.andc orphan (.tag .integerOrigin word) (.tag .sig word),
       .or special (.tag .nat word) (.tag .extended word), .or special special orphan,
       .shri special special bit, .andi special special 1], special)

def expectedSpecial (cache : Cache) (r : Register) (site : Nat) : List Primitive × Value :=
  if r = 0 ∨ r = 1 then ([], .literal 0)
  else match cache.format r with
  | .nat => ([], .literal 1)
  | .binary | .significand => ([], .literal 0)
  | .unknown =>
    let (row, flag) := referenceBitLocation r
    ([.andc (.scratch (site + 1)) (.tag .integerOrigin row) (.tag .sig row),
      .or (.scratch site) (.tag .nat row) (.tag .extended row),
      .or (.scratch site) (.scratch site) (.scratch (site + 1)),
      .shri (.scratch site) (.scratch site) flag, .andi (.scratch site) (.scratch site) 1], .scratch site)

private theorem fixedRegister (r : Register) : r ≤ 1 ↔ r = 0 ∨ r = 1 := by bv_decide

theorem special_matches (cache : Cache) (r : Register) (site : Nat) :
    cSpecial cache r site = expectedSpecial cache r site := by
  simp only [cSpecial, expectedSpecial, fixedRegister, location_matches]
  split
  · rfl
  · cases cache.format r <;> rfl

def cSigSelect (cache : Cache) (r : Register) (site : Nat) : List Primitive × Value :=
  if r ≤ 1 then ([], .literal 1)
  else if cache.format r != .unknown then
    ([], .literal (if cache.format r = .significand then 1 else 0))
  else
    let (word, bit) := cBitLocation r
    (bitRead .sig word bit site, .scratch site)

def expectedSigSelect (cache : Cache) (r : Register) (site : Nat) : List Primitive × Value :=
  if r = 0 ∨ r = 1 then ([], .literal 1)
  else match cache.format r with
  | .significand => ([], .literal 1)
  | .binary | .nat => ([], .literal 0)
  | .unknown =>
    let (row, flag) := referenceBitLocation r
    (bitRead .sig row flag site, .scratch site)

theorem sigSelect_matches (cache : Cache) (r : Register) (site : Nat) :
    cSigSelect cache r site = expectedSigSelect cache r site := by
  simp only [cSigSelect, expectedSigSelect, fixedRegister, location_matches]
  split
  · rfl
  · cases cache.format r <;> rfl

def cReadSignificand (cache : Cache) (r : Register) (site : Nat) : List Primitive × Value :=
  let value := Value.scratch site
  if r ≤ 1 then ([.move value (.literal (if r = 0 then 0 else 1#64 <<< 63#64))], value)
  else
    let exponent := Value.scratch (site + 1)
    let (testOps, test) := cSigSelect cache r (site + 2)
    ([.andi value (.register r) 0x000fffffffffffff, .shli value value 11,
      .andi exponent (.register r) 0x7ff0000000000000, .isNonzero exponent exponent,
      .shli exponent exponent 63, .or value value exponent] ++
      testOps ++ [.selectNonzero value test (.register r) value], value)

def expectedReadSignificand (cache : Cache) (r : Register) (site : Nat) : List Primitive × Value :=
  let value := Value.scratch site
  if r = 0 ∨ r = 1 then
    ([.move value (.literal (if r = 0 then 0 else 0x8000000000000000))], value)
  else
    let exponent := Value.scratch (site + 1)
    let (testOps, test) := expectedSigSelect cache r (site + 2)
    ([.andi value (.register r) ((1#64 <<< 52#64) - 1), .shli value value (63 - 52),
      .andi exponent (.register r) (((1#64 <<< 11#64) - 1) <<< 52#64),
      .isNonzero exponent exponent, .shli exponent exponent 63, .or value value exponent] ++
      testOps ++ [.selectNonzero value test (.register r) value], value)

theorem readSignificand_matches (cache : Cache) (r : Register) (site : Nat) :
    cReadSignificand cache r site = expectedReadSignificand cache r site := by
  simp only [cReadSignificand, expectedReadSignificand, fixedRegister, sigSelect_matches]
  split <;> rfl

private def cMarkWritten (cache : Cache) (r : Register) : List Primitive :=
  let bank := if r ≥ 32 then 2 else 1
  (if cache.written &&& bank = 0 then [.ori .psr .psr (if r ≥ 32 then 32 else 16)] else []) ++
  (if r ≥ 32 ∧ cache.rotationLive = false then [.setRotatingLive] else [])

private def expectedMarkWritten (cache : Cache) (r : Register) : List Primitive :=
  let high := decide (32 ≤ r)
  (if cache.written.getLsbD (if high then 1 else 0) then []
   else [.ori .psr .psr (if high then 1#64 <<< 5#64 else 1#64 <<< 4#64)]) ++
  (if high && !cache.rotationLive then [.setRotatingLive] else [])

private theorem markWritten_matches (cache : Cache) (r : Register) :
    cMarkWritten cache r = expectedMarkWritten cache r := by
  have low : (cache.written &&& 1#2 = 0#2) ↔ cache.written.getLsbD 0 = false := by
    generalize cache.written = sets
    bv_decide
  have high : (cache.written &&& 2#2 = 0#2) ↔ cache.written.getLsbD 1 = false := by
    generalize cache.written = sets
    bv_decide
  by_cases highBank : 32#7 ≤ r
  · cases live : cache.rotationLive <;> cases flag : cache.written[1] <;>
      simp [cMarkWritten, expectedMarkWritten, highBank, high, live, flag]
  · cases live : cache.rotationLive <;> cases flag : cache.written[0] <;>
      simp [cMarkWritten, expectedMarkWritten, highBank, low, live, flag]

def cWriteSignificand (cache : Cache) (r : Register) (value : Value) : List Primitive :=
  if r ≤ 1 then []
  else
    let (word, bit) := cBitLocation r
    let mask := 1#64 <<< BitVec.ofNat 64 bit
    let nat := Value.tag .nat word
    let sig := Value.tag .sig word
    let origin := Value.tag .integerOrigin word
    let extension := Value.tag .extended word
    [.move (.register r) value, .andi nat nat (~~~mask), .ori sig sig mask, .ori origin origin mask,
      .storeIntegerOrigin r (.register r), .andi extension extension (~~~mask)] ++ cMarkWritten cache r

def expectedWriteSignificand (cache : Cache) (r : Register) (value : Value) : List Primitive :=
  if r = 0 ∨ r = 1 then []
  else
    let (row, bit) := referenceBitLocation r
    let marker := 1#64 <<< BitVec.ofNat 64 bit
    let andTag (tag : PackedTag) := Primitive.andi (.tag tag row) (.tag tag row) (~~~marker)
    let orTag (tag : PackedTag) := Primitive.ori (.tag tag row) (.tag tag row) marker
    [.move (.register r) value, andTag .nat, orTag .sig, orTag .integerOrigin,
      .storeIntegerOrigin r (.register r), andTag .extended] ++ expectedMarkWritten cache r

theorem writeSignificand_matches (cache : Cache) (r : Register) (value : Value) :
    cWriteSignificand cache r value = expectedWriteSignificand cache r value := by
  simp only [cWriteSignificand, expectedWriteSignificand, fixedRegister, location_matches, markWritten_matches]

end IA64FpBitwise
