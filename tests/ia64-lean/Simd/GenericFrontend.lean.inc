
namespace IA64Simd.Emission.GenericRequest

open IA64Alu IA64Add
open IA64GenericTail (Abi ExitOptions)
open FullDecodeSpec (Form Observation BundleContract aBundle aBundleEncoding templateBits validTemplate)
open FullDecodeImplementation

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

inductive SlotEmission where
  | bookkeeping (op : SlotBookkeeping)
  | nat (op : IrValueInsn)
  | data (op : DataEmission)
  | comparison (op : ComparisonOp AluLabel)
  deriving DecidableEq

def cNat (o : AluSlotOptions) (kind : NatTransfer) (d a b : Fin 128) : List SlotEmission :=
  ((cOrdinaryPackedNaT kind d a b o.masksClear o.masksSet o.masksDirty).flatMap
    (cIrValue o.valueCaps ∘ bindNaTOp)).map .nat

def nat (o : AluSlotOptions) (kind : NatTransfer) (d a b : Fin 128) : List SlotEmission :=
  ((ordinaryPackedNaTSpec kind d a b o.masksClear o.masksSet o.masksDirty).flatMap
    (irValueSpec o.valueCaps ∘ bindNaTOp)).map .nat

theorem natPublication (o : AluSlotOptions) (kind : NatTransfer) (d a b : Fin 128) :
    cNat o kind d a b = nat o kind d a b := by
  have ir := funext (irValue_match o.valueCaps)
  simp [cNat, nat, packedOrdinary_match, ir]

def cData (o : AluSlotOptions) (caps : ScalarChoices) : Request → List SlotEmission
  | .natFromOne d a => cNat o (.unary .base .left) d a 0
  | .natFromTwo d a b => cNat o (.binary .base .left .right) d a b
  | op => (dataEmission caps op).map .data

def data (o : AluSlotOptions) (caps : ScalarChoices) : Request → List SlotEmission
  | .natFromOne d a => nat o (.unary .base .left) d a 0
  | .natFromTwo d a b => nat o (.binary .base .left .right) d a b
  | op => (dataEmission caps op).map .data

theorem dataPublication (o : AluSlotOptions) (caps : ScalarChoices) (r : Request) :
    cData o caps r = data o caps r := by
  cases r <;> simp [cData, data, natPublication]

def cCompareData (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (o : AluSlotOptions) (form : CompareForm) (caps : VecChoices) (i : IA64Tcg.Slot) :
    List SlotEmission :=
  let (width, op, selector) := cCompareDescriptor form
  (cCompareOps host abi site width op selector caps i.dst i.r2 i.r3).map .comparison ++
    cNat o (.binary .base .left .right) i.dst i.r2 i.r3

def compareData (abi : Abi) (site : Nat) (o : AluSlotOptions) (form : CompareForm)
    (caps : VecChoices) (i : IA64Tcg.Slot) : List SlotEmission :=
  let (width, op, selector) := compareDescriptor form
  (compareOps abi site width op selector caps i.dst i.r2 i.r3).map .comparison ++
    nat o (.binary .base .left .right) i.dst i.r2 i.r3

theorem compareDataPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (o : AluSlotOptions) (form : CompareForm) (caps : VecChoices) (i : IA64Tcg.Slot) :
    cCompareData host abi site o form caps i = compareData abi site o form caps i := by
  simp only [cCompareData, compareData, compareDescriptorPublication]
  cases form <;> simp [compareDescriptor, compareRequestPublication, natPublication]

def compareFormat : CompareForm → Form
  | .pcmp1_eq => .a9 0 9 0 0
  | .pcmp1_gt => .a9 0 9 1 1
  | .pcmp2_eq => .a9 1 9 0 0
  | .pcmp2_gt => .a9 1 9 1 1
  | .pcmp4_eq => .a9 2 9 0 0
  | .pcmp4_gt => .a9 2 9 1 1
  | .pmax1_u => .iMajorSeven .i2 0 2 1 (some 1)
  | .pmin1_u => .iMajorSeven .i2 0 2 1 (some 0)
  | .pmax2 => .iMajorSeven .i2 1 2 3 (some 1)
  | .pmin2 => .iMajorSeven .i2 1 2 3 (some 0)

def compareDecode : CompareForm → Word → Word → Word → BitVec 2 → Observation
  | .pcmp1_eq => bundlePCMP1_EQ
  | .pcmp1_gt => bundlePCMP1_GT
  | .pcmp2_eq => bundlePCMP2_EQ
  | .pcmp2_gt => bundlePCMP2_GT
  | .pcmp4_eq => bundlePCMP4_EQ
  | .pcmp4_gt => bundlePCMP4_GT
  | .pmax1_u => bundlePMAX1_U
  | .pmin1_u => bundlePMIN1_U
  | .pmax2 => bundlePMAX2
  | .pmin2 => bundlePMIN2

theorem compareDecodeContract (form : CompareForm) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (compareFormat form) (compareDecode form) := by
  cases form
  · exact PCMP1_EQ_complete
  · exact PCMP1_GT_complete
  · exact PCMP2_EQ_complete
  · exact PCMP2_GT_complete
  · exact PCMP4_EQ_complete
  · exact PCMP4_GT_complete
  · exact PMAX1_U_complete
  · exact PMIN1_U_complete
  · exact PMAX2_complete
  · exact PMIN2_complete

inductive Tag where
  | narrow (half subtract : Bool)
  | addShift (left : Bool)
  | shift (wide : Bool) (direction : Direction)
  | compare (form : CompareForm)

def Tag.form : Tag → Form
  | .narrow half subtract => narrowFormat half subtract
  | .addShift left => addShiftFormat left
  | .shift wide direction => shiftFormat wide direction
  | .compare f => compareFormat f

def Tag.wire : Tag → Word → Word → Word → BitVec 2 → Observation
  | .narrow half subtract => narrowDecode half subtract
  | .addShift left => addShiftDecode left
  | .shift wide direction => shiftDecode wide direction
  | .compare f => compareDecode f

theorem tagDecoder (tag : Tag) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit tag.form tag.wire := by
  cases tag with
  | narrow half subtract => exact narrowDecodeContract half subtract
  | addShift left => exact addShiftDecodeContract left
  | shift wide direction => exact shiftDecodeContract wide direction
  | compare f => exact compareDecodeContract f

structure FrontendChoices where
  vector : Choices
  scalar : ScalarChoices
  comparison : VecChoices

def cSelectedData (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (o : AluSlotOptions) (caps : FrontendChoices) (i : IA64Tcg.Slot) : Tag → List SlotEmission
  | .narrow half subtract =>
    (cNarrow (narrowWidth half) subtract (i.imm.setWidth 2) caps.vector i.dst i.r2 i.r3).flatMap
      (cData o caps.scalar)
  | .addShift left =>
    (cShiftAdd host abi site left i.imm.toNat caps.vector i.dst i.r2 i.r3).flatMap (cData o caps.scalar)
  | .shift wide direction =>
    (cShift direction (shiftWidth wide) caps.vector (optionalCount i.imm) i.dst i.r2 i.r3).flatMap
      (cData o caps.scalar)
  | .compare form => cCompareData host abi site o form caps.comparison i

def selectedData (abi : Abi) (site : Nat) (o : AluSlotOptions) (caps : FrontendChoices)
    (i : IA64Tcg.Slot) : Tag → List SlotEmission
  | .narrow half subtract =>
    (narrow (narrowWidth half) subtract (i.imm.setWidth 2) caps.vector i.dst i.r2 i.r3).flatMap
      (data o caps.scalar)
  | .addShift left =>
    (shiftAdd abi site left i.imm.toNat caps.vector i.dst i.r2 i.r3).flatMap (data o caps.scalar)
  | .shift wide direction =>
    (shift direction (shiftWidth wide) caps.vector (optionalCount i.imm) i.dst i.r2 i.r3).flatMap
      (data o caps.scalar)
  | .compare form => compareData abi site o form caps.comparison i

theorem selectedDataPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (o : AluSlotOptions) (caps : FrontendChoices) (i : IA64Tcg.Slot) (tag : Tag) :
    cSelectedData host abi site o caps i tag = selectedData abi site o caps i tag := by
  have physical := funext (dataPublication o caps.scalar)
  cases tag <;> simp [cSelectedData, selectedData, physical, narrowPublication, shiftAddPublication,
    shiftPublication, compareDataPublication]

def applyData (body : List SlotEmission) : List PublishedAluOp → List SlotEmission :=
  List.flatMap fun
    | .bookkeeping op => [.bookkeeping op]
    | .value _ => body

def cFrontend (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (caps : FrontendChoices) (tag : Tag) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    Option (List SlotEmission) :=
  (publishSlot (sourceTail host abi) o exit site (cSlotProgram s o i [valuePosition] none)).map
    (applyData (cSelectedData host abi (16 * site + 13) o caps i tag))

def frontend (abi : Abi) (exit : ExitOptions) (site : Nat) (caps : FrontendChoices) (tag : Tag)
    (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) : Option (List SlotEmission) :=
  (publishSlot (expectedTail abi) o exit site (slotSpec s o i [valuePosition] none)).map
    (applyData (selectedData abi (16 * site + 13) o caps i tag))

theorem frontendPublication (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions)
    (site : Nat) (caps : FrontendChoices) (tag : Tag) (s : IA64Slot.State) (o : AluSlotOptions)
    (i : IA64Tcg.Slot) (flags : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false) :
    cFrontend host abi exit site caps tag s o i = frontend abi exit site caps tag s o i := by
  simp [cFrontend, frontend, slotProgram_match _ _ _ _ _ flags, sourceTail_matches,
    selectedDataPublication]

theorem frontendTotal (abi : Abi) (exit : ExitOptions) (site : Nat) (caps : FrontendChoices)
    (tag : Tag) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    (frontend abi exit site caps tag s o i).isSome = true := by
  have supported := slotSupported (expectedTail abi) s o exit site i [valuePosition] none
  simpa [frontend] using supported

def frontendSlot (emit : AluSlotOptions → IA64Tcg.Slot → Option (List SlotEmission))
    (o : AluSlotOptions) (wire : Observation) (stop : Bool) : Option (List SlotEmission) :=
  if wire.getLsbD 394 then emit {o with nextGroup := stop} (emittedRecord wire) else none

def FrontendContract : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (caps : FrontendChoices) (tag : Tag) (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2),
  let actual := frontendSlot (cFrontend host abi exit site caps tag s) o
    (tag.wire low high ip index) (cStop (templateBits low) index)
  let expected := frontendSlot (frontend abi exit site caps tag s) o
    (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit tag.form low high ip index)
    (templateAddStop (templateBits low) index)
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    tag.form low high index → actual.isSome = true)

theorem selectedFrontendPublication : FrontendContract := by
  intro host abi exit site caps tag s o low high ip index
  obtain ⟨same, present⟩ := tagDecoder tag low high ip index
  rw [← same]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit tag.form low high index
  · have live := present.mpr admitted
    have stop := emittedStop_matches (templateBits low) index admitted.1
    let i := emittedRecord (tag.wire low high ip index)
    have flags : i.malformed = false ∧ i.illegalPlacement = false ∧
        i.reservedField = false ∧ i.missingFeature = false := ⟨rfl,rfl,rfl,rfl⟩
    let next : AluSlotOptions := {o with nextGroup := templateAddStop (templateBits low) index}
    have complete := frontendPublication host abi exit site caps tag s next i flags
    simp only [frontendSlot, live, if_true, stop]
    refine ⟨complete, fun _ => ?_⟩
    change (cFrontend host abi exit site caps tag s next i).isSome = true
    rw [complete]
    exact frontendTotal abi exit site caps tag s next i
  · have absent : (tag.wire low high ip index).getLsbD 394 = false := by
      cases detected : (tag.wire low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp detected))
    simp only [frontendSlot, absent, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun invalid => False.elim (admitted invalid)⟩

end IA64Simd.Emission.GenericRequest
