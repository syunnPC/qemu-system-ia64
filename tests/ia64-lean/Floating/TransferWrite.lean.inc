/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64SetfPublication

open IA64Alu
open IA64FpBitwise (Cache Register Value Primitive PackedTag)
open IA64GenericTail (Abi Operation)

inductive Opcode where
  | SETF_D | SETF_S | SETF_SIG | SETF_EXP
  deriving DecidableEq

inductive Label where
  | zero | slow | done
  deriving DecidableEq

inductive WriteOp where
  | fp (op : Primitive)
  | extractSign (dst src : Value)
  | addi (dst src : Value) (imm : BitVec 64)
  | branchI64 (condition : ValueCond) (test : Value) (literal : BitVec 64) (label : Label)
  | call (single : Bool) (dst : Register) (src : Value)
  | jump (target : Label)
  | label (target : Label)

private def grArg (r : Register) : Value :=
  if r = 0 then .literal 0 else .gr r

private def cWriteBinary (cache : Cache) (r : Register) (src : Value) : List Primitive :=
  if r ≤ 1 then []
  else
    let (word, bit) := IA64FpBitwise.cBitLocation r
    let mask := ~~~(1#64 <<< bit)
    let clear (tag : PackedTag) := Primitive.andi (.tag tag word) (.tag tag word) mask
    [.move (.register r) src, clear .nat, clear .sig, clear .integerOrigin, clear .extended] ++
      IA64FpBitwise.cMarkWritten cache r

private def binarySpec (cache : Cache) (r : Register) (src : Value) : List Primitive :=
  if r = 0 ∨ r = 1 then []
  else
    let (word, bit) := IA64FpBitwise.referenceBitLocation r
    let clear (tag : PackedTag) := Primitive.andi (.tag tag word) (.tag tag word) (~~~(1#64 <<< bit))
    [.move (.register r) src, clear .nat, clear .sig, clear .integerOrigin, clear .extended] ++
      IA64FpBitwise.expectedMarkWritten cache r

private theorem binary_matches (cache : Cache) (r : Register) (src : Value) :
    cWriteBinary cache r src = binarySpec cache r src := by
  simp only [cWriteBinary, binarySpec, IA64FpBitwise.fixedRegister, IA64FpBitwise.location_matches,
    IA64FpBitwise.markWritten_matches]

private def cReadNat (r : Register) : List Primitive × Value :=
  if r = 0 then ([], .literal 0)
  else
    let temp := Value.scratch 4
    let (word, bit) := IA64FpBitwise.cBitLocation r
    ([.shri temp (.grNat word) bit, .andi temp temp 1], temp)

private def readNatSpec (r : Register) : List Primitive × Value :=
  if r = 0 then ([], .literal 0)
  else
    let temp := Value.scratch 4
    let (word, bit) := IA64FpBitwise.referenceBitLocation r
    ([.shri temp (.grNat word) bit, .andi temp temp 1], temp)

private theorem readNat_matches (r : Register) : cReadNat r = readNatSpec r := by
  simp only [cReadNat, readNatSpec, IA64FpBitwise.location_matches]

private def cWriteNat (r : Register) (src : Value) : List Primitive :=
  if r ≤ 1 then []
  else
    let temp := Value.scratch 5
    let (word, bit) := IA64FpBitwise.cBitLocation r
    let slot := Value.tag .nat word
    let clear (tag : PackedTag) := Primitive.band (.tag tag word) (.tag tag word) temp
    [.andi temp src 1, .shli temp temp bit, .andi slot slot (~~~(1#64 <<< bit)),
      .or slot slot temp, .bnot temp temp, clear .sig, clear .integerOrigin, clear .extended]

private def writeNatSpec (r : Register) (src : Value) : List Primitive :=
  if r = 0 ∨ r = 1 then []
  else
    let shifted := Value.scratch 5
    let (word, bit) := IA64FpBitwise.referenceBitLocation r
    let frNat := Value.tag .nat word
    let filter (tag : PackedTag) := Primitive.band (.tag tag word) (.tag tag word) shifted
    [.andi shifted src 1, .shli shifted shifted bit, .andi frNat frNat (~~~(1#64 <<< bit)),
      .or frNat frNat shifted, .bnot shifted shifted, filter .sig, filter .integerOrigin, filter .extended]

private theorem writeNat_matches (r : Register) (src : Value) : cWriteNat r src = writeNatSpec r src := by
  simp only [cWriteNat, writeNatSpec, IA64FpBitwise.fixedRegister, IA64FpBitwise.location_matches]

private def cPropagateNaT (dst src : Register) : List WriteOp :=
  if dst ≤ 1 then [] else
    let (load, tag) := cReadNat src
    (load ++ cWriteNat dst tag).map .fp

private def propagateSpec (dst src : Register) : List WriteOp :=
  if dst = 0 ∨ dst = 1 then [] else
    let (load, tag) := readNatSpec src
    (load ++ writeNatSpec dst tag).map .fp

private theorem propagate_matches (dst src : Register) :
    cPropagateNaT dst src = propagateSpec dst src := by
  simp only [cPropagateNaT, propagateSpec, IA64FpBitwise.fixedRegister, readNat_matches, writeNat_matches]

private def cSingle (cache : Cache) (r : Register) (value : Value) : List WriteOp :=
  let mag := Value.scratch 0
  let sign := Value.scratch 1
  let exponent := Value.scratch 2
  [.fp (.andi mag value 2147483647), .extractSign sign value, .fp (.shli sign sign 63),
    .branchI64 .eq mag 0 .zero, .fp (.shri exponent mag 23), .addi exponent exponent (-1),
    .branchI64 .gtu exponent 253 .slow, .fp (.shli mag mag 29), .addi mag mag (0x380#64 <<< 52),
    .fp (.or sign sign mag), .label .zero] ++
      (cWriteBinary cache r sign).map .fp ++
      [.jump .done, .label .slow, .call true r value, .label .done]

private def singleSpec (cache : Cache) (r : Register) (value : Value) : List WriteOp :=
  let magnitude := Value.scratch 0
  let result := Value.scratch 1
  let biasedExponent := Value.scratch 2
  [.fp (.andi magnitude value 0x7fffffff), .extractSign result value,
    .fp (.shli result result 63), .branchI64 .eq magnitude 0 .zero,
    .fp (.shri biasedExponent magnitude 23), .addi biasedExponent biasedExponent 0xffffffffffffffff,
    .branchI64 .gtu biasedExponent (254 - 1) .slow, .fp (.shli magnitude magnitude (52 - 23)),
    .addi magnitude magnitude 0x3800000000000000, .fp (.or result result magnitude), .label .zero] ++
      (binarySpec cache r result).map .fp ++
      [.jump .done, .label .slow, .call true r value, .label .done]

private theorem single_matches (cache : Cache) (r : Register) (value : Value) :
    cSingle cache r value = singleSpec cache r value := by
  simp only [cSingle, singleSpec, binary_matches]
  rfl

def cBody (cache : Cache) (dst src : Register) (op : Opcode) : List WriteOp :=
  let v := grArg src
  (match op with
    | .SETF_D => (cWriteBinary cache dst v).map .fp
    | .SETF_S => cSingle cache dst v
    | .SETF_SIG => (IA64FpBitwise.cWriteSignificand cache dst v).map .fp
    | .SETF_EXP => [.call false dst v]) ++ cPropagateNaT dst src

def bodySpec (cache : Cache) (dst src : Register) (op : Opcode) : List WriteOp :=
  let value := if src = 0 then Value.literal 0 else .gr src
  (match op with
    | .SETF_D => (binarySpec cache dst value).map .fp
    | .SETF_S => singleSpec cache dst value
    | .SETF_SIG => (IA64FpBitwise.expectedWriteSignificand cache dst value).map .fp
    | .SETF_EXP => [.call false dst value]) ++ propagateSpec dst src

theorem body_matches (cache : Cache) (dst src : Register) (op : Opcode) :
    cBody cache dst src op = bodySpec cache dst src op := by
  cases op <;>
    simp only [cBody, bodySpec, grArg, propagate_matches, binary_matches, single_matches,
      IA64FpBitwise.writeSignificand_matches]

end IA64SetfPublication
