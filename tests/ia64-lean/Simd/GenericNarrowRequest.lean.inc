/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission.GenericRequest

open IA64GenericTail (Abi Operand Operation Ref)
open FullDecodeSpec (Form Observation BundleContract aBundle aBundleEncoding)
open FullDecodeImplementation

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

abbrev Word := BitVec 64

inductive Scalar where
  | gr (index : Fin 128)
  | literal (value : Word)
  | result | count | boundedCount
  | scratch (index : Nat)
  | laneA (index : Nat) | laneB (index : Nat) | laneResult (index : Nat)
  deriving DecidableEq

def gr (reg : Fin 128) : Scalar :=
  if reg.val = 0 then .literal 0 else .gr reg

inductive ScalarBinary where
  | add | sub | minSigned | maxSigned | shl | shr | sar | and | or
  deriving DecidableEq

inductive Vector where
  | left | right | result | mask | bitTrue | bitNot
  deriving DecidableEq

inductive VectorOpcode where
  | ssadd | usadd | sssub | ussub | cmpEq
  | shli | sari | shri | shls | sars | shrs
  | bitSelect | bitAnd | bitAndc | bitOr | bitNot | bitXor
  deriving DecidableEq

inductive VectorArgument where
  | vector (r : Vector)
  | immediate (i : Nat)
  | count32
  | allOnes
  deriving DecidableEq

structure VectorCall where
  opcode : VectorOpcode
  vece : Nat
  dst : Vector
  args : List VectorArgument
  deriving DecidableEq

-- VectorCall always denotes V64. Scalar constructors retain their exact
-- generic TCG API operands before scalar legalization.
inductive Request where
  | moveI64 (dst src : Scalar)
  | wrapI64 (width : LaneWidth) (subtract : Bool) (dst a b : Scalar)
  | extractI64 (sign : Bool) (dst source : Scalar) (offset width : Nat)
  | binaryI64 (kind : ScalarBinary) (dst a b : Scalar)
  | shiftI64 (kind : ScalarBinary) (dst a : Scalar) (amount : Nat)
  | movcondGtuI64 (dst a b ifTrue ifFalse : Scalar)
  | extrlI64I32 (src : Scalar)
  | duplicateV64 (dst : Vector) (src : Scalar)
  | moveV64 (dst src : Vector)
  | vectorIR (call : VectorCall)
  | expandV64 (call : VectorCall)
  | vectorToI64 (dst : Scalar) (src : Vector)
  | storeVectorScratch (src : Vector)
  | loadVectorScratch (dst : Scalar)
  | call (op : Operation)
  | natFromOne (dst source : Fin 128)
  | natFromTwo (dst left right : Fin 128)
  deriving DecidableEq

structure Choices where
  duplication : Bool
  operation : VectorOpcode → Nat → VecSupport
  vectorToI64 : Bool
  bitSelect : Bool
  bitAndc : Bool
  bitNot : Bool

def cIssue (caps : Choices) (call : VectorCall) : List Request :=
  let available := caps.operation call.opcode call.vece
  if available = .direct then [.vectorIR call]
  else if available = .expansion then [.expandV64 call] else []

def issue (can : VecSupport) (call : VectorCall) : List Request :=
  match can with
  | .direct => [.vectorIR call]
  | .expansion => [.expandV64 call]
  | .absent => []

theorem issuePublication (caps : Choices) (call : VectorCall) :
    cIssue caps call = issue (caps.operation call.opcode call.vece) call := by
  unfold cIssue
  cases caps.operation call.opcode call.vece <;> rfl

def vectorOutput (caps : Choices) (src : Vector) : List Request :=
  if caps.vectorToI64 then [.vectorToI64 .result src]
  else [.storeVectorScratch src, .loadVectorScratch .result]

def vectorPair (opcode : VectorOpcode) (vece : Nat) (dst a b : Vector) : VectorCall :=
  ⟨opcode, vece, dst, [.vector a, .vector b]⟩

def packLane (mask : Word) (offset : Nat) (src : Scalar) : List Request :=
  [.binaryI64 .and src src (.literal mask), .shiftI64 .shl src src offset,
   .binaryI64 .or .result .result src]

def saturatingOpcode (subtract signed : Bool) : VectorOpcode :=
  if subtract then if signed then .sssub else .ussub
  else if signed then .ssadd else .usadd

def cVece : LaneWidth → Nat
  | .byte => 0
  | .halfword => 1
  | .word => 2

def cLaneMask (bits : Nat) : Word := (1#64 <<< BitVec.ofNat 64 bits) - 1

def cNarrowScalar (width : LaneWidth) (subtract : Bool) (saturation : BitVec 2)
    (left right : Scalar) : List Request :=
  let bits := width.bits
  let signed := saturation == 1
  let minimum := if signed then -(1#64 <<< BitVec.ofNat 64 (bits - 1)) else 0
  let maximum := if signed then (1#64 <<< BitVec.ofNat 64 (bits - 1)) - 1 else cLaneMask bits
  .moveI64 .result (.literal 0) :: (List.range (64 / bits)).flatMap fun i =>
    let dst := Scalar.laneResult i
    [.extractI64 signed (.laneA i) left (i * bits) bits,
     .extractI64 (signed || saturation == 3) (.laneB i) right (i * bits) bits,
     .binaryI64 (if subtract then .sub else .add) dst (.laneA i) (.laneB i),
     .binaryI64 .maxSigned dst dst (.literal minimum), .binaryI64 .minSigned dst dst (.literal maximum)] ++
    packLane (cLaneMask bits) (i * bits) dst

def scalarBounds (width : LaneWidth) (saturation : BitVec 2) : Word × Word :=
  if saturation = 1 then
    match width with
    | .byte => (-128, 127)
    | .halfword => (-32768, 32767)
    | .word => (-2147483648, 2147483647)
  else (0, fullLane width)

def narrowScalar (width : LaneWidth) (op : ScalarBinary) (saturation : BitVec 2)
    (left right : Scalar) : List Request :=
  let bounds := scalarBounds width saturation
  .moveI64 .result (.literal 0) :: (List.range (64 / width.bits)).flatMap fun lane =>
    let out := Scalar.laneResult lane
    let shift := lane * width.bits
    [.extractI64 (saturation == 1) (.laneA lane) left shift width.bits,
     .extractI64 (saturation == 1 || saturation == 3) (.laneB lane) right shift width.bits,
     .binaryI64 op out (.laneA lane) (.laneB lane), .binaryI64 .maxSigned out out (.literal bounds.1),
     .binaryI64 .minSigned out out (.literal bounds.2)] ++ packLane (fullLane width) shift out

private theorem fourModes (mode : BitVec 2) : mode = 0#2 ∨ mode = 1#2 ∨ mode = 2#2 ∨ mode = 3#2 := by
  bv_decide

theorem narrowScalarPublication (width : LaneWidth) (subtract : Bool) (mode : BitVec 2)
    (a b : Scalar) :
    cNarrowScalar width subtract mode a b =
      narrowScalar width (if subtract then .sub else .add) mode a b := by
  rcases fourModes mode with rfl | rfl | rfl | rfl <;> cases width <;> rfl

def cNarrow (width : LaneWidth) (subtract : Bool) (mode : BitVec 2) (caps : Choices)
    (dst r2 r3 : Fin 128) : List Request :=
  if dst.val = 0 then [] else
    let a := gr r2
    let b := gr r3
    let op := saturatingOpcode subtract (mode == 1)
    let vector := vectorPair op (cVece width) .result .left .right
    let calculation := if mode = 0 then [.wrapI64 width subtract .result a b]
      else if (mode == 1 || mode == 2) && caps.duplication &&
          caps.operation vector.opcode vector.vece != .absent then
        [.duplicateV64 .left a, .duplicateV64 .right b] ++ cIssue caps vector ++ vectorOutput caps .result
      else cNarrowScalar width subtract mode a b
    calculation ++ [.moveI64 (.gr dst) .result, .natFromTwo dst r2 r3]

def narrow (width : LaneWidth) (subtract : Bool) (mode : BitVec 2) (caps : Choices)
    (dst r2 r3 : Fin 128) : List Request :=
  let a := gr r2
  let b := gr r3
  let scalar := narrowScalar width (if subtract then .sub else .add) mode a b
  let packed := fun sign =>
    let opcode := saturatingOpcode subtract sign
    let operation := caps.operation opcode (cVece width)
    match caps.duplication, operation with
    | true, .direct | true, .expansion =>
        [.duplicateV64 .left a, .duplicateV64 .right b] ++
        issue operation (vectorPair opcode (cVece width) .result .left .right) ++ vectorOutput caps .result
    | _, _ => scalar
  if dst.val = 0 then [] else
    (if mode = 0 then [.wrapI64 width subtract .result a b]
     else if mode = 1 then packed true else if mode = 2 then packed false else scalar) ++
    [.moveI64 (.gr dst) .result, .natFromTwo dst r2 r3]

theorem narrowPublication (width : LaneWidth) (subtract : Bool) (mode : BitVec 2) (caps : Choices)
    (dst r2 r3 : Fin 128) : cNarrow width subtract mode caps dst r2 r3 = narrow width subtract mode caps dst r2 r3 := by
  rcases fourModes mode with rfl | rfl | rfl | rfl
  · simp [cNarrow, narrow]
  · cases d : caps.duplication <;>
      cases h : caps.operation (saturatingOpcode subtract true) (cVece width) <;>
      simp [cNarrow, narrow, d, h, vectorPair, issuePublication, narrowScalarPublication]
  · cases d : caps.duplication <;>
      cases h : caps.operation (saturatingOpcode subtract false) (cVece width) <;>
      simp [cNarrow, narrow, d, h, vectorPair, issuePublication, narrowScalarPublication]
  · simp [cNarrow, narrow, narrowScalarPublication]

end IA64Simd.Emission.GenericRequest
