/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64.IA32Logic

def byteSwap32Spec (word : BitVec 64) : BitVec 64 :=
  0#32 ++ word.extractLsb' 0 8 ++ word.extractLsb' 8 8 ++
    word.extractLsb' 16 8 ++ word.extractLsb' 24 8

theorem byteSwapFallback_matches (word : BitVec 64) :
    cBswapFallback word = byteSwap32Spec word := by
  dsimp only [cBswapFallback, byteSwap32Spec]
  bv_decide

def bswapFormSpec (primary opcode : BitVec 8) : BitVec 8 :=
  if primary = 0xf ∧ opcode.extractLsb' 3 5 = 0x19 then (8#8 ||| (opcode &&& 7))
  else 0

theorem bswapForm_matches (primary opcode : BitVec 8) :
    cBswapForm primary opcode = bswapFormSpec primary opcode := by
  dsimp only [cBswapForm, bswapFormSpec]
  bv_decide

theorem bswapIA32Register_matches (primary opcode : BitVec 8) (reads : BitVec 3 → BitVec 64) :
    let form := cBswapForm primary opcode
    (if form.getLsbD 3 then
      some (cBswapFallback (reads (form.setWidth 3)))
    else none) =
    (if primary = 0xf ∧ opcode.extractLsb' 3 5 = 0x19 then
      some (byteSwap32Spec (reads (opcode.setWidth 3)))
    else none) := by
  simp only [bswapForm_matches, bswapFormSpec, byteSwapFallback_matches]
  split
  · have parsed : (8#8 ||| (opcode &&& 7)).getLsbD 3 = true ∧
        (8#8 ||| (opcode &&& 7)).setWidth 3 = opcode.setWidth 3 := by bv_decide
    simp only [parsed.1, parsed.2, if_true]
  · rfl

inductive ByteSwapPublication where
  | directZeroExtending
  | scalarExpansion
  deriving DecidableEq

def cBswapPublish (capability : Bool) : ByteSwapPublication :=
  if capability then .directZeroExtending else .scalarExpansion

def bswapPublishedValue (published : ByteSwapPublication) (word : BitVec 64) : BitVec 64 :=
  match published with
  | .directZeroExtending => byteSwap32Spec word
  | .scalarExpansion => cBswapFallback word

def cBswapWriteback (capability : Bool) (primary opcode : BitVec 8)
    (reads : BitVec 3 → BitVec 64) : Option (BitVec 3 → BitVec 64) :=
  let form := cBswapForm primary opcode
  let register := form.setWidth 3
  if form.getLsbD 3 then
    some fun index =>
      if index = register then
        cRegisterWrite 2 register (reads register) (bswapPublishedValue (cBswapPublish capability) (reads register))
      else reads index
  else none

def bswapWritebackSpec (primary opcode : BitVec 8) (reads : BitVec 3 → BitVec 64) :
    Option (BitVec 3 → BitVec 64) :=
  if primary = 0xf ∧ opcode.extractLsb' 3 5 = 0x19 then
    some fun index => if index = opcode.setWidth 3 then byteSwap32Spec (reads index) else reads index
  else none

private theorem bswapWrite32 (register : BitVec 3) (old word : BitVec 64) :
    cRegisterWrite 2 register old (byteSwap32Spec word) = byteSwap32Spec word := by
  dsimp only [cRegisterWrite, byteSwap32Spec]
  bv_decide

theorem bswapWriteback_matches (capability : Bool) (primary opcode : BitVec 8)
    (reads : BitVec 3 → BitVec 64) :
    cBswapWriteback capability primary opcode reads = bswapWritebackSpec primary opcode reads := by
  simp only [cBswapWriteback, bswapWritebackSpec, bswapForm_matches, bswapFormSpec]
  split
  · have parsed : (8#8 ||| (opcode &&& 7)).getLsbD 3 = true ∧
        (8#8 ||| (opcode &&& 7)).setWidth 3 = opcode.setWidth 3 := by bv_decide
    cases capability <;> simp only [parsed.1, parsed.2, if_true, cBswapPublish,
      Bool.false_eq_true, if_false, bswapPublishedValue, byteSwapFallback_matches, bswapWrite32]
    all_goals
      congr
      funext index
      by_cases selected : index = opcode.setWidth 3 <;> simp [selected]
  · rfl

-- The SDM specifies the defined 32-bit register form in Vol. 4 p. 4:39.
theorem bswapRegisterPublication :
(∀ primary opcode : BitVec 8, cBswapForm primary opcode = bswapFormSpec primary opcode) ∧
(∀ (native : Bool), cBswapPublish native =
    if native then ByteSwapPublication.directZeroExtending else ByteSwapPublication.scalarExpansion) ∧
(∀ (native : Bool) (primary opcode : BitVec 8) (reads : BitVec 3 → BitVec 64),
    cBswapWriteback native primary opcode reads = bswapWritebackSpec primary opcode reads) :=
  ⟨bswapForm_matches, fun _ => rfl, bswapWriteback_matches⟩

end IA64.IA32Logic
