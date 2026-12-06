
namespace IA64Simd.Emission.GenericRequest

open FullDecodeSpec (Form UnitCode Slot Observation BundleContract aRecord aBundle aBundleEncoding slotBits)
open FullDecodeImplementation

inductive Direction where | left | arithmetic | logical
  deriving DecidableEq

def Direction.immediate : Direction → VectorOpcode
  | .left => .shli
  | .arithmetic => .sari
  | .logical => .shri

def Direction.variable : Direction → VectorOpcode
  | .left => .shls
  | .arithmetic => .sars
  | .logical => .shrs

def Direction.scalar : Direction → ScalarBinary
  | .left => .shl
  | .arithmetic => .sar
  | .logical => .shr

def cImmediateShift (direction : Direction) (width : LaneWidth) (caps : Choices)
    (source : Scalar) (count : Nat) : Option (List Request) :=
  let opcode := direction.immediate
  let vece := cVece width
  let bits := width.bits
  if count = 0 then some [.moveI64 .result source]
  else if count ≥ bits && direction != .arithmetic then some [.moveI64 .result (.literal 0)]
  else
    let clamped := if count ≥ bits then bits - 1 else count
    if caps.duplication && caps.operation opcode vece != .absent then
      some ([.duplicateV64 .left source] ++
        cIssue caps ⟨opcode, vece, .result, [.vector .left, .immediate clamped]⟩ ++ vectorOutput caps .result)
    else none

def immediateShift (direction : Direction) (width : LaneWidth) (caps : Choices)
    (source : Scalar) (count : Nat) : Option (List Request) :=
  let opcode := direction.immediate
  let vece := cVece width
  if count = 0 then some [.moveI64 .result source]
  else if width.bits ≤ count && direction != .arithmetic then some [.moveI64 .result (.literal 0)]
  else
    match caps.duplication, caps.operation opcode vece with
    | true, .direct | true, .expansion =>
      let bounded := min count (width.bits - 1)
      let request : VectorCall := ⟨opcode, vece, .result, [.vector .left, .immediate bounded]⟩
      some ([.duplicateV64 .left source] ++ issue (caps.operation opcode vece) request ++ vectorOutput caps .result)
    | _, _ => none

theorem immediateShiftPublication (direction : Direction) (width : LaneWidth) (caps : Choices)
    (source : Scalar) (count : Nat) : cImmediateShift direction width caps source count =
      immediateShift direction width caps source count := by
  have limit : (if count ≥ width.bits then width.bits - 1 else count) = min count (width.bits - 1) := by
    by_cases over : count ≥ width.bits
    · rw [if_pos over, Nat.min_eq_right (by omega)]
    · rw [if_neg over, Nat.min_eq_left (by omega)]
  cases d : caps.duplication <;>
    cases h : caps.operation direction.immediate (cVece width) <;>
    simp [cImmediateShift, immediateShift, d, h, limit, issuePublication]

def shiftScalar (direction : Direction) (width : LaneWidth) (source : Scalar) : List Request :=
  .moveI64 .result (.literal 0) :: (List.range (64 / width.bits)).flatMap fun lane =>
    let value := Scalar.laneResult lane
    let offset := lane * width.bits
    [.extractI64 (direction == .arithmetic) value source offset width.bits,
     .binaryI64 direction.scalar value value .boundedCount] ++
      packLane (cLaneMask width.bits) offset value

def shiftCountPrelude (width : LaneWidth) (source : Scalar) : List Request :=
  let bound : Scalar := .literal (BitVec.ofNat 64 width.bits)
  [.moveI64 .count source, .movcondGtuI64 .boundedCount .count bound bound .count]

def cVariableShift (direction : Direction) (width : LaneWidth) (caps : Choices)
    (source counter : Scalar) : List Request :=
  let op := direction.variable
  let vece := cVece width
  let data := if caps.duplication && caps.operation op vece != .absent then
    [.extrlI64I32 .boundedCount, .duplicateV64 .left source] ++
      cIssue caps ⟨op, vece, .result, [.vector .left, .count32]⟩ ++ vectorOutput caps .result
    else shiftScalar direction width source
  shiftCountPrelude width counter ++ data

def variableShift (direction : Direction) (width : LaneWidth) (caps : Choices)
    (source counter : Scalar) : List Request :=
  let op := direction.variable
  let vece := cVece width
  let data := match caps.duplication, caps.operation op vece with
    | true, .direct | true, .expansion =>
      [.extrlI64I32 .boundedCount, .duplicateV64 .left source] ++
        issue (caps.operation op vece) ⟨op, vece, .result, [.vector .left, .count32]⟩ ++ vectorOutput caps .result
    | _, _ => shiftScalar direction width source
  shiftCountPrelude width counter ++ data

theorem variableShiftPublication (direction : Direction) (width : LaneWidth) (caps : Choices)
    (source counter : Scalar) : cVariableShift direction width caps source counter =
      variableShift direction width caps source counter := by
  cases d : caps.duplication <;>
    cases h : caps.operation direction.variable (cVece width) <;>
    simp [cVariableShift, variableShift, d, h, issuePublication]

def shiftParameters (direction : Direction) (r2 r3 : Fin 128) : Fin 128 × Fin 128 :=
  match direction with
  | .left => (r2, r3)
  | _ => (r3, r2)

def cShift (direction : Direction) (width : LaneWidth) (caps : Choices) (immediate : Option Nat)
    (dst r2 r3 : Fin 128) : List Request :=
  if dst.val = 0 then [] else
    let (value, countReg) := shiftParameters direction r2 r3
    let source := gr value
    let data := match immediate with
      | some count =>
        (cImmediateShift direction width caps source count).getD
          (cVariableShift direction width caps source (.literal (BitVec.ofNat 64 count)))
      | none => cVariableShift direction width caps source (gr countReg)
    data ++ [.moveI64 (.gr dst) .result] ++
      (if immediate.isSome then [.natFromOne dst value] else [.natFromTwo dst r2 r3])

def shift (direction : Direction) (width : LaneWidth) (caps : Choices) (immediate : Option Nat)
    (dst r2 r3 : Fin 128) : List Request :=
  if dst.val = 0 then [] else
    let (value, countReg) := shiftParameters direction r2 r3
    let source := gr value
    match immediate with
    | none => variableShift direction width caps source (gr countReg) ++
        [.moveI64 (.gr dst) .result, .natFromTwo dst r2 r3]
    | some count =>
      let vector := immediateShift direction width caps source count
      let data := vector.getD (variableShift direction width caps source (.literal (BitVec.ofNat 64 count)))
      data ++ [.moveI64 (.gr dst) .result, .natFromOne dst value]

theorem shiftPublication (direction : Direction) (width : LaneWidth) (caps : Choices)
    (immediate : Option Nat) (dst r2 r3 : Fin 128) :
    cShift direction width caps immediate dst r2 r3 = shift direction width caps immediate dst r2 r3 := by
  cases immediate <;> simp [cShift, shift, immediateShiftPublication, variableShiftPublication, List.append_assoc]

end IA64Simd.Emission.GenericRequest
