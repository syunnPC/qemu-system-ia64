
namespace IA64Simd.Emission.GenericRequest

open FullDecodeSpec (Form UnitCode Slot Observation BundleContract aRecord aBundle aBundleEncoding slotBits)
open FullDecodeImplementation

def narrowWidth (half : Bool) : LaneWidth := if half then .halfword else .byte

def narrowFormat (half subtract : Bool) : Form :=
  .a9 (if half then 1 else 0) (if subtract then 1 else 0) 0 3

def narrowDecode (half subtract : Bool) : Word → Word → Word → BitVec 2 → Observation :=
  if half then if subtract then bundlePSUB2 else bundlePADD2
  else if subtract then bundlePSUB1 else bundlePADD1

theorem narrowDecodeContract (half subtract : Bool) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (narrowFormat half subtract) (narrowDecode half subtract) := by
  cases half <;> cases subtract
  · exact PADD1_complete
  · exact PSUB1_complete
  · exact PADD2_complete
  · exact PSUB2_complete

private def requestOperands (wire : Observation) : Fin 128 × Fin 128 × Fin 128 × BitVec 2 :=
  ⟨(wire.extractLsb' 210 7).toFin, (wire.extractLsb' 202 7).toFin,
   (wire.extractLsb' 194 7).toFin, wire.extractLsb' 82 2⟩

def narrowOperands (raw : Slot) : Fin 128 × Fin 128 × Fin 128 × BitVec 2 :=
  ⟨(raw.extractLsb' 6 7).toFin, (raw.extractLsb' 13 7).toFin,
   (raw.extractLsb' 20 7).toFin, raw.extractLsb' 27 2⟩

theorem narrowRecordPublication (half subtract : Bool) (unit : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) :
    requestOperands (aRecord (narrowFormat half subtract) unit raw ip (index.zeroExtend 8)) =
      narrowOperands raw := by
  let wire := aRecord (narrowFormat half subtract) unit raw ip (index.zeroExtend 8)
  have fields : wire.extractLsb' 210 7 = raw.extractLsb' 6 7 ∧
      wire.extractLsb' 202 7 = raw.extractLsb' 13 7 ∧
      wire.extractLsb' 194 7 = raw.extractLsb' 20 7 ∧
      wire.extractLsb' 82 2 = raw.extractLsb' 27 2 := by
    cases half <;> cases subtract <;>
      dsimp [wire, narrowFormat, FullDecodeSpec.aRecord, FullDecodeSpec.aRecordTail,
        FullDecodeSpec.aImm, FullDecodeSpec.aR1, FullDecodeSpec.aR2,
        FullDecodeSpec.aR3, FullDecodeSpec.reg] <;> bv_decide
  rcases fields with ⟨d, a, b, imm⟩
  change requestOperands wire = _
  simp [requestOperands, narrowOperands, d, a, b, imm]

def cNarrowBundle (half subtract : Bool) (caps : Choices) (low high ip : Word) (index : BitVec 2) :
    Option (List Request) :=
  let wire := narrowDecode half subtract low high ip index
  if wire.getLsbD 394 then
    let (d, a, b, mode) := requestOperands wire
    some (cNarrow (narrowWidth half) subtract mode caps d a b)
  else none

def NarrowContract (half subtract : Bool) : Prop :=
  ∀ (caps : Choices) (low high ip : Word) (index : BitVec 2),
  let actual := cNarrowBundle half subtract caps low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (narrowFormat half subtract)
    low high ip index
  let expected := if wire.getLsbD 394 then
    let (d, a, b, mode) := narrowOperands (slotBits low high index)
    some (narrow (narrowWidth half) subtract mode caps d a b)
    else none
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (narrowFormat half subtract) low high index → actual.isSome = true)

theorem narrowBundlePublication (half subtract : Bool) : NarrowContract half subtract := by
  intro caps low high ip index
  obtain ⟨same, live⟩ := narrowDecodeContract half subtract low high ip index
  rw [← same]
  by_cases legal : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (narrowFormat half subtract) low high index
  · have recognized := live.mpr legal
    have operands : requestOperands (narrowDecode half subtract low high ip index) =
        narrowOperands (slotBits low high index) := by
      rw [same]
      obtain ⟨valid, range, unit, bits⟩ := legal
      simp only [aBundle, if_pos (And.intro valid range), FullDecodeSpec.aOpcode,
        if_pos (And.intro unit bits), narrowRecordPublication]
    simp only [cNarrowBundle, recognized, if_true, operands, narrowPublication, Option.isSome_some,
      and_self, implies_true]
  · have absent : (narrowDecode half subtract low high ip index).getLsbD 394 = false := by
      cases matched : (narrowDecode half subtract low high ip index).getLsbD 394
      · rfl
      · exact False.elim (legal (live.mp matched))
    simp only [cNarrowBundle, absent, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (legal impossible)⟩

theorem padd1Requests : NarrowContract false false := narrowBundlePublication false false
theorem psub1Requests : NarrowContract false true := narrowBundlePublication false true
theorem padd2Requests : NarrowContract true false := narrowBundlePublication true false
theorem psub2Requests : NarrowContract true true := narrowBundlePublication true true

end IA64Simd.Emission.GenericRequest
