
namespace IA64Simd.Emission.GenericRequest

open IA64GenericTail (Abi)
open FullDecodeSpec (Form UnitCode Slot Observation BundleContract aRecord aBundle aBundleEncoding slotBits)
open FullDecodeImplementation

private abbrev Fields := Fin 128 × Fin 128 × Fin 128 × Word

private def wireFields (wire : Observation) : Fields :=
  ⟨(wire.extractLsb' 210 7).toFin, (wire.extractLsb' 202 7).toFin,
    (wire.extractLsb' 194 7).toFin, wire.extractLsb' 82 64⟩

private def wireProgram (build : Fields → List Request) (wire : Observation) :
    Option (List Request) :=
  if wire.getLsbD 394 then some (build (wireFields wire)) else none

private def rawProgram (build : Fields → List Request) (wire : Observation)
    (raw : Fields) : Option (List Request) :=
  if wire.getLsbD 394 then some (build raw) else none

private theorem bundleProgram (format : Form) (decode : Word → Word → Word → BitVec 2 → Observation)
    (cBody body : Fields → List Request) (record : Slot → Fields)
    (decoder : BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format decode)
    (operandShape : ∀ (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2),
      wireFields (aRecord format u raw ip (index.zeroExtend 8)) = record raw)
    (bodyShape : ∀ fields, cBody fields = body fields) (low high ip : Word) (index : BitVec 2) :
    wireProgram cBody (decode low high ip index) =
        rawProgram body (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format low high ip index)
          (record (slotBits low high index)) ∧
      (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format low high index →
        (wireProgram cBody (decode low high ip index)).isSome = true) := by
  obtain ⟨same, present⟩ := decoder low high ip index
  rw [← same]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format low high index
  · have live := present.mpr admitted
    have fields : wireFields (decode low high ip index) = record (slotBits low high index) := by
      rw [same]
      obtain ⟨valid, bounded, legal, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), FullDecodeSpec.aOpcode,
        if_pos (And.intro legal bits), operandShape]
    simp only [wireProgram, rawProgram, live, if_true, fields, bodyShape, Option.isSome_some,
      and_self, implies_true]
  · have absent : (decode low high ip index).getLsbD 394 = false := by
      cases matchKind : (decode low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp matchKind))
    simp only [wireProgram, rawProgram, absent, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

def addShiftFormat (left : Bool) : Form := .a10 (if left then 4 else 6)

def addShiftDecode (left : Bool) := if left then bundlePSHLADD2 else bundlePSHRADD2

theorem addShiftDecodeContract (left : Bool) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (addShiftFormat left) (addShiftDecode left) := by
  cases left
  · exact PSHRADD2_complete
  · exact PSHLADD2_complete

def addShiftFields (raw : Slot) : Fields :=
  ⟨(raw.extractLsb' 6 7).toFin, (raw.extractLsb' 13 7).toFin, (raw.extractLsb' 20 7).toFin,
    (raw.extractLsb' 27 2).zeroExtend 64 + 1⟩

theorem addShiftRecord (left : Bool) (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    wireFields (aRecord (addShiftFormat left) u raw ip (index.zeroExtend 8)) = addShiftFields raw := by
  let wire := aRecord (addShiftFormat left) u raw ip (index.zeroExtend 8)
  have h : wire.extractLsb' 210 7 = raw.extractLsb' 6 7 ∧
      wire.extractLsb' 202 7 = raw.extractLsb' 13 7 ∧ wire.extractLsb' 194 7 = raw.extractLsb' 20 7 ∧
      wire.extractLsb' 82 64 = (raw.extractLsb' 27 2).zeroExtend 64 + 1 := by
    cases left <;> dsimp [wire, addShiftFormat, FullDecodeSpec.aRecord, FullDecodeSpec.aRecordTail,
      FullDecodeSpec.aR1, FullDecodeSpec.aR2, FullDecodeSpec.aR3, FullDecodeSpec.aImm, FullDecodeSpec.reg] <;>
      bv_decide
  rcases h with ⟨d, a, b, count⟩
  change wireFields wire = _
  simp [wireFields, addShiftFields, d, a, b, count]

theorem addShiftCount (left : Bool) (raw : Slot) (encoding : FullDecodeSpec.aEncoding (addShiftFormat left) raw) :
    let count := (addShiftFields raw).2.2.2
    (1#64 ≤ count ∧ count ≤ 3#64) := by
  have mode : raw.extractLsb' 27 2 ≤ 2 := by
    cases left <;> exact encoding.2.2.2.2.2
  dsimp only [addShiftFields]
  bv_decide

def AddShiftContract (left : Bool) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (caps : Choices) (low high ip : Word)
    (index : BitVec 2),
  let wire := addShiftDecode left low high ip index
  let actual := wireProgram (fun (dst, a, b, count) => cShiftAdd host abi site left count.toNat caps dst a b) wire
  let expected := rawProgram (fun (dst, a, b, count) => shiftAdd abi site left count.toNat caps dst a b)
    (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (addShiftFormat left) low high ip index)
    (addShiftFields (slotBits low high index))
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (addShiftFormat left) low high index → actual.isSome = true)

theorem addShiftBundlePublication (left : Bool) : AddShiftContract left := by
  intro host abi site caps low high ip index
  exact bundleProgram (addShiftFormat left) _ _ _ _ (addShiftDecodeContract left) (addShiftRecord left)
    (by rintro ⟨d, a, b, count⟩; exact shiftAddPublication host abi site left count.toNat caps d a b)
    low high ip index

theorem pshladdRequests : AddShiftContract true := addShiftBundlePublication true
theorem pshraddRequests : AddShiftContract false := addShiftBundlePublication false

def shiftWidth (wide : Bool) : LaneWidth := if wide then .word else .halfword

def shiftFormat (wide : Bool) : Direction → Form
  | .left => .iShift (if wide then 2 else 1) true false
  | .arithmetic => .iShift (if wide then 2 else 1) false false
  | .logical => .iShift (if wide then 2 else 1) false true

def shiftDecode (wide : Bool) (direction : Direction) :=
  match wide, direction with
  | false, .left => bundlePSHL2
  | false, .arithmetic => bundlePSHR2
  | false, .logical => bundlePSHR2_U
  | true, .left => bundlePSHL4
  | true, .arithmetic => bundlePSHR4
  | true, .logical => bundlePSHR4_U

theorem shiftDecodeContract (wide : Bool) (direction : Direction) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (shiftFormat wide direction) (shiftDecode wide direction) := by
  cases wide <;> cases direction
  · exact PSHL2_complete
  · exact PSHR2_complete
  · exact PSHR2_U_complete
  · exact PSHL4_complete
  · exact PSHR4_complete
  · exact PSHR4_U_complete

def shiftFields (direction : Direction) (raw : Slot) : Fields :=
  let register := raw.extractLsb' 34 2 = 0
  let left := direction = .left
  ⟨(raw.extractLsb' 6 7).toFin,
    (if left ∨ register then raw.extractLsb' 13 7 else 0).toFin,
    (if left ∧ ¬register then 0 else raw.extractLsb' 20 7).toFin,
    if register then -1 else if left then 31 - (raw.extractLsb' 20 5).zeroExtend 64
    else (raw.extractLsb' 14 5).zeroExtend 64⟩

theorem shiftRecord (wide : Bool) (direction : Direction) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) :
    wireFields (aRecord (shiftFormat wide direction) u raw ip (index.zeroExtend 8)) =
      shiftFields direction raw := by
  let wire := aRecord (shiftFormat wide direction) u raw ip (index.zeroExtend 8)
  let register := raw.extractLsb' 34 2 = 0
  let left := direction = .left
  have fields : wire.extractLsb' 210 7 = raw.extractLsb' 6 7 ∧
      wire.extractLsb' 202 7 = (if left ∨ register then raw.extractLsb' 13 7 else 0) ∧
      wire.extractLsb' 194 7 = (if left ∧ ¬register then 0 else raw.extractLsb' 20 7) ∧
      wire.extractLsb' 82 64 = (if register then -1 else if left then 31 - (raw.extractLsb' 20 5).zeroExtend 64
        else (raw.extractLsb' 14 5).zeroExtend 64) := by
    cases wide <;> cases direction <;>
      dsimp [wire, register, left, shiftFormat, FullDecodeSpec.aRecord, FullDecodeSpec.aRecordTail,
        FullDecodeSpec.aR1, FullDecodeSpec.aR2, FullDecodeSpec.aR3, FullDecodeSpec.aImm,
        FullDecodeSpec.iShiftImmediate, FullDecodeSpec.iRegisterCount, FullDecodeSpec.iShiftR2,
        FullDecodeSpec.iShiftR3, FullDecodeSpec.reg] <;> bv_decide
  rcases fields with ⟨d, a, b, count⟩
  change wireFields wire = _
  simp [wireFields, shiftFields, d, a, b, count, register, left]

def optionalCount (value : Word) : Option Nat := if value.msb then none else some value.toNat

def ShiftContract (wide : Bool) (direction : Direction) : Prop :=
  ∀ (caps : Choices) (low high ip : Word) (index : BitVec 2),
  let wire := shiftDecode wide direction low high ip index
  let actual := wireProgram (fun (dst, a, b, value) =>
    cShift direction (shiftWidth wide) caps (optionalCount value) dst a b) wire
  let expected := rawProgram (fun (dst, a, b, value) =>
    shift direction (shiftWidth wide) caps (optionalCount value) dst a b)
    (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (shiftFormat wide direction) low high ip index)
    (shiftFields direction (slotBits low high index))
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (shiftFormat wide direction) low high index → actual.isSome = true)

theorem shiftBundlePublication (wide : Bool) (direction : Direction) : ShiftContract wide direction := by
  intro caps low high ip index
  exact bundleProgram (shiftFormat wide direction) _ _ _ _ (shiftDecodeContract wide direction)
    (shiftRecord wide direction)
    (by rintro ⟨d, a, b, count⟩; exact shiftPublication direction (shiftWidth wide) caps (optionalCount count) d a b)
    low high ip index

theorem pshl2Requests : ShiftContract false .left := shiftBundlePublication false .left
theorem pshl4Requests : ShiftContract true .left := shiftBundlePublication true .left
theorem pshr2Requests : ShiftContract false .arithmetic := shiftBundlePublication false .arithmetic
theorem pshr4Requests : ShiftContract true .arithmetic := shiftBundlePublication true .arithmetic
theorem pshr2uRequests : ShiftContract false .logical := shiftBundlePublication false .logical
theorem pshr4uRequests : ShiftContract true .logical := shiftBundlePublication true .logical

end IA64Simd.Emission.GenericRequest
