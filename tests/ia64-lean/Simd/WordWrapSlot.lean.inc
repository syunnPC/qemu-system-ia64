/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

open IA64Alu IA64Add FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

def cWrapWordSlot (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (subtract : Bool) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    Option (List PublishedAluOp) :=
  let data := cWrapWord (Label := AluLabel) (16 * site + 13) subtract i.dst i.r2 i.r3
  (publishSlot (sourceTail host abi) o exit site (cSlotProgram s o i [valuePosition] none)).map
    (replaceBody (cBinaryBody o i data))

def wrapWordSlot (abi : Abi) (exit : ExitOptions) (site : Nat) (subtract : Bool)
    (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) : Option (List PublishedAluOp) :=
  let data := wrapWord (Label := AluLabel) (16 * site + 13) subtract i.dst i.r2 i.r3
  (publishSlot (expectedTail abi) o exit site (slotSpec s o i [valuePosition] none)).map
    (replaceBody (binaryBody o i data))

theorem wrapWordSlotPublication (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions)
    (site : Nat) (subtract : Bool) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (flags : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false) :
    cWrapWordSlot host abi exit site subtract s o i = wrapWordSlot abi exit site subtract s o i := by
  simp [cWrapWordSlot, wrapWordSlot, wrapWordDataPublication, binaryBodyPublication,
    slotProgram_match _ _ _ _ _ flags, sourceTail_matches]

def wrapWordEncoding (subtract : Bool) : Form :=
  .a9 2 (if subtract then 1 else 0) 0 0

def wrapWordWire (subtract : Bool) :=
  if subtract then bundlePSUB4 else bundlePADD4

theorem wrapWordDecode (subtract : Bool) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (wrapWordEncoding subtract) (wrapWordWire subtract) := by
  cases subtract
  · exact PADD4_complete
  · exact PSUB4_complete

theorem wrapWordImm (subtract : Bool) (unit : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) :
    (emittedRecord (aRecord (wrapWordEncoding subtract) unit raw ip (index.zeroExtend 8))).imm =
      (raw.extractLsb' 27 2).zeroExtend 64 := by
  cases subtract <;>
    dsimp only [emittedRecord, projectedADD, wrapWordEncoding, aRecord, aRecordTail, aImm] <;>
    bv_decide

theorem wrapWordMode (subtract : Bool) (raw : Slot)
    (enc : aEncoding (wrapWordEncoding subtract) raw) : raw.extractLsb' 27 2 = 0 := by
  have low : raw.extractLsb' 27 2 ≤ 0#2 := enc.2.2.2.2.2
  bv_decide

def cWrapWordBundle (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (subtract : Bool) (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) : Option (List PublishedAluOp) :=
  let wire := wrapWordWire subtract low high ip index
  let i := emittedRecord wire
  if wire.getLsbD 394 && (i.imm &&& 3 == 0) then
    cWrapWordSlot host abi exit site subtract s {o with nextGroup := cStop (templateBits low) index} i
  else none

def publishedWrapWord (subtract : Bool) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) (index : BitVec 2),
  let actual := cWrapWordBundle host abi exit site subtract s o low high ip index
  let inSpec := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (wrapWordEncoding subtract) low high ip index
  let expected := if inSpec.getLsbD 394 then
    wrapWordSlot abi exit site subtract s {o with nextGroup := templateAddStop (templateBits low) index}
      (emittedRecord inSpec)
    else none
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (wrapWordEncoding subtract) low high index → actual.isSome = true)

theorem wrapWordBundlePublication (subtract : Bool) : publishedWrapWord subtract := by
  intro host abi exit site s o low high ip index
  obtain ⟨equalWire, present⟩ := wrapWordDecode subtract low high ip index
  rw [← equalWire]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (wrapWordEncoding subtract) low high index
  · have live := present.mpr admitted
    have stop := emittedStop_matches (templateBits low) index admitted.1
    have imm : (emittedRecord (wrapWordWire subtract low high ip index)).imm = 0 := by
      rw [equalWire]
      obtain ⟨valid, bounded, unit, enc⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit enc)]
      rw [wrapWordImm, wrapWordMode subtract _ enc]
      decide
    let d := emittedRecord (wrapWordWire subtract low high ip index)
    have flags : d.malformed = false ∧ d.illegalPlacement = false ∧
        d.reservedField = false ∧ d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have emission := wrapWordSlotPublication host abi exit site subtract s
      {o with nextGroup := templateAddStop (templateBits low) index} d flags
    have total : (wrapWordSlot abi exit site subtract s
        {o with nextGroup := templateAddStop (templateBits low) index} d).isSome = true := by
      simpa [wrapWordSlot] using slotSupported (expectedTail abi) s
        {o with nextGroup := templateAddStop (templateBits low) index} exit site d [valuePosition] none
    have enabled : ((wrapWordWire subtract low high ip index).getLsbD 394 &&
          (((emittedRecord (wrapWordWire subtract low high ip index)).imm &&& 3) == 0)) = true := by
      rw [live, imm]
      decide
    simp only [cWrapWordBundle]
    rw [if_pos enabled]
    simp only [live, if_true, stop]
    exact ⟨emission, fun _ => emission.symm ▸ total⟩
  · have dead : (wrapWordWire subtract low high ip index).getLsbD 394 = false := by
      cases live : (wrapWordWire subtract low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cWrapWordBundle, dead, Bool.false_and, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

theorem padd4Publication : publishedWrapWord false := wrapWordBundlePublication false
theorem psub4Publication : publishedWrapWord true := wrapWordBundlePublication true

end IA64Simd.Emission
