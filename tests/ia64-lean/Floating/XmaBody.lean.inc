/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64XmaPublication

inductive Opcode where
  | XMA_L | XMA_H | XMA_HU | XMPY_HU
  deriving DecidableEq

structure Registers where
  target : BitVec 7
  addend : BitVec 7
  left : BitVec 7
  right : BitVec 7

structure Cache where
  formats : BitVec 7 → Format
  lowestBit : LowestBit
  writeFacts : IA64FpBitwise.Cache

def cMode : Opcode → Nat
  | .XMA_L => 0
  | .XMA_H => 1
  | .XMA_HU => 2
  | .XMPY_HU => 3

private def cSources (mode : Nat) (r : Registers) : List (BitVec 7) :=
  [r.left, r.right] ++ if mode = 3 then [] else [r.addend]

private def expectedSources (op : Opcode) (r : Registers) : List (BitVec 7) :=
  if op = .XMPY_HU then [r.left, r.right] else [r.left, r.right, r.addend]

private theorem sources_match (op : Opcode) (r : Registers) :
    cSources (cMode op) r = expectedSources op r := by
  cases op <;> rfl

private def cRegMask (word : Nat) (r : BitVec 7) : Word :=
  if r > 1 ∧ r.toNat / 64 = word then 1#64 <<< (r.toNat % 64) else 0

private def expectedRegMask (word : Nat) (r : BitVec 7) : Word :=
  if r ≠ 0 ∧ r ≠ 1 ∧ (if r.getLsbD 6 then 1 else 0) = word then
    1#64 <<< (r.extractLsb' 0 6).toNat
  else 0

private theorem regMask_match (word : Nat) (r : BitVec 7) :
    cRegMask word r = expectedRegMask word r := by
  have legal : r > 1 ↔ r ≠ 0 ∧ r ≠ 1 := by bv_decide
  have loc := IA64FpBitwise.location_matches r
  have row := congrArg Prod.fst loc
  have bit := congrArg Prod.snd loc
  simp only [IA64FpBitwise.cBitLocation, IA64FpBitwise.referenceBitLocation] at row bit
  simp only [cRegMask, expectedRegMask, legal, row, bit, and_assoc]

private def sourceWordMask (word : Nat) (sources : List (BitVec 7)) : Word :=
  sources.foldr (fun r mask => cRegMask word r ||| mask) 0

private def expectedWordMask (word : Nat) (sources : List (BitVec 7)) : Word :=
  (sources.map (expectedRegMask word)).foldr (· ||| ·) 0

private theorem wordMask_match (word : Nat) (sources : List (BitVec 7)) :
    sourceWordMask word sources = expectedWordMask word sources := by
  induction sources with
  | nil => rfl
  | cons r rest ih =>
    change (cRegMask word r ||| sourceWordMask word rest) =
      (expectedRegMask word r ||| expectedWordMask word rest)
    rw [regMask_match, ih]

private def rowFormats (cache : Cache) (word : Nat) (bit : Fin 64) : Format :=
  cache.formats (BitVec.ofNat 7 (word * 64 + bit.val))

inductive RawOp where
  | readTags (temp word : Nat) (mask : Word)
  | addKnownTags (temp : Nat) (mask : Word)
  | missingBits (dst : Nat) (read : Option Nat) (known flags : Word)
  | combineMissing (dst extra : Nat)
  | branchFast (test : Nat)
  | helper (target addend left right : BitVec 7) (mode : Nat)
  | jumpDone
  | fast
  | wide (w : Op)
  | tagWrite (op : IA64FpBitwise.Primitive)
  | done
  deriving DecidableEq

private def readOps (runtime known : Word) (temp row : Nat) : List RawOp :=
  if runtime = 0 then []
  else [.readTags temp row runtime, .addKnownTags temp known]

private def missing (runtime known flags : Word) (temp word : Nat) : List RawOp :=
  readOps runtime known temp word ++ [.missingBits (temp + 1)
    (if runtime = 0 then none else some temp) known flags]

private def cCheckMask (cache : Cache) (row : Nat) (base : Word) (site : Nat) : List RawOp :=
  if base = 0 then [] else
    let scanned := sourceScan (rowFormats cache row) cache.lowestBit ⟨base, base, 0⟩
    missing scanned.runtime scanned.known base site row

private def expectedCheckMask (cache : Cache) (row : Nat) (base : Word) (site : Nat) : List RawOp :=
  if base = 0 then [] else
    missing (expectedMask (rowFormats cache row) base .unknown) (expectedMask (rowFormats cache row) base .sig)
      base site row

private theorem checkMask_matches (cache : Cache) (row : Nat) (base : Word) (site : Nat) :
    cCheckMask cache row base site = expectedCheckMask cache row base site := by
  have masks := packedMasks_match (rowFormats cache row) cache.lowestBit base
  simp only [cCheckMask, expectedCheckMask, masks.1, masks.2]

private def combineChecks (lower upper : Word) (op : RawOp) (blocks : List RawOp) : List RawOp :=
  if lower = 0 ∧ upper = 0 then []
  else
    let missing := if lower = 0 then 5 else 3
    blocks ++ (if lower ≠ 0 ∧ upper ≠ 0 then [.combineMissing 3 5] else []) ++
      [.branchFast missing, op, .jumpDone, .fast]

private def fixedSignificand (r : BitVec 7) : Ref :=
  if r = 0 then .literal 0 else if r = 1 then .literal (1#64 <<< 63) else .fr r

private def cWide (opt : Capabilities) (mode : Nat) (i : Registers) : List Op :=
  let lo := Ref.scratch 0
  let hi := Ref.scratch 1
  let mul := if mode = 1 then cSigned else cUnsigned
  mul opt lo hi (fixedSignificand i.left) (fixedSignificand i.right) 6 ++
    if mode ≠ 3 then cAccumulate opt lo hi (fixedSignificand i.addend) 11 else []

private def expectedWide (opt : Capabilities) (op : Opcode) (i : Registers) : List Op :=
  let lo := Ref.scratch 0
  let hi := Ref.scratch 1
  let mul := if op = .XMA_H then referenceSigned else referenceUnsigned
  let wide := mul opt lo hi (fixedSignificand i.left) (fixedSignificand i.right) 6
  wide ++ if op = .XMPY_HU then [] else referenceAccumulate opt lo hi (fixedSignificand i.addend) 11

private theorem wide_matches (opt : Capabilities) (op : Opcode) (i : Registers) :
    cWide opt (cMode op) i = expectedWide opt op i := by
  cases op <;> simp [cWide, expectedWide, cMode, unsigned_matches, signed_matches, accumulate_matches]

private def cFallback (mode : Nat) (i : Registers) : RawOp :=
  .helper i.target (if mode = 3 then 0 else i.addend) i.left i.right mode

private def expectedFallback (op : Opcode) (i : Registers) : RawOp :=
  match op with
  | .XMA_L => .helper i.target i.addend i.left i.right 0
  | .XMA_H => .helper i.target i.addend i.left i.right 1
  | .XMA_HU => .helper i.target i.addend i.left i.right 2
  | .XMPY_HU => .helper i.target 0 i.left i.right 3

private theorem fallback_matches (op : Opcode) (i : Registers) :
    cFallback (cMode op) i = expectedFallback op i := by cases op <;> rfl

private def resultRegister (op : Opcode) : IA64FpBitwise.Value :=
  if op = .XMA_L then .scratch 0 else .scratch 1

def cBody (cache : Cache) (opt : Capabilities) (op : Opcode) (i : Registers) : List RawOp :=
  let mode := cMode op
  let regs := cSources mode i
  let lower := sourceWordMask 0 regs
  let upper := sourceWordMask 1 regs
  let checks := cCheckMask cache 0 lower 2 ++ cCheckMask cache 1 upper 4
  let chosen := if mode = 0 then IA64FpBitwise.Value.scratch 0 else .scratch 1
  combineChecks lower upper (cFallback mode i) checks ++
    (cWide opt mode i).map .wide ++
    (IA64FpBitwise.cWriteSignificand cache.writeFacts i.target chosen).map .tagWrite ++
    if lower = 0 ∧ upper = 0 then [] else [.done]

def expectedBody (cache : Cache) (opt : Capabilities) (op : Opcode) (i : Registers) : List RawOp :=
  let sources := expectedSources op i
  let low := expectedWordMask 0 sources
  let high := expectedWordMask 1 sources
  let headers := expectedCheckMask cache 0 low 2 ++ expectedCheckMask cache 1 high 4
  combineChecks low high (expectedFallback op i) headers ++
    (expectedWide opt op i).map .wide ++
    (IA64FpBitwise.expectedWriteSignificand cache.writeFacts i.target (resultRegister op)).map .tagWrite ++
    if low = 0 ∧ high = 0 then [] else [.done]

theorem body_matches (cache : Cache) (opt : Capabilities) (op : Opcode) (i : Registers) :
    cBody cache opt op i = expectedBody cache opt op i := by
  have result :
      (if cMode op = 0 then IA64FpBitwise.Value.scratch 0 else .scratch 1) = resultRegister op := by
    cases op <;> rfl
  simp only [cBody, expectedBody, sources_match, wordMask_match, checkMask_matches, wide_matches,
    fallback_matches, result, IA64FpBitwise.writeSignificand_matches]

end IA64XmaPublication
