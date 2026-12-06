/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

open IA64Alu IA64Add FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

def cMux1Slot (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (swap : Bool) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (mode : MuxByteMode) : Option (List PublishedAluOp) :=
  cUnarySlot host abi exit site s o i
    (cMux1 (16 * site + 13) (o.valueCaps.supportsLowExtract 8) swap mode i.dst i.r2)

def mux1Slot (abi : Abi) (exit : ExitOptions) (site : Nat) (swap : Bool)
    (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) (mode : MuxByteMode) :
    Option (List PublishedAluOp) :=
  unarySlot abi exit site s o i
    (mux1 (16 * site + 13) (o.valueCaps.supportsLowExtract 8) swap mode i.dst i.r2)

theorem mux1SlotPublication (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions)
    (site : Nat) (swap : Bool) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (mode : MuxByteMode)
    (flags : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false) :
    cMux1Slot host abi exit site swap s o i mode = mux1Slot abi exit site swap s o i mode := by
  simp [cMux1Slot, mux1Slot, mux1DataPublication, unarySlotPublication _ _ _ _ _ _ _ _ flags]

def mux1Encoding : Form := .iMajorSeven .i3 0 3 2 (some 2)

def mux1WireDispatch
    (emit : IA64Tcg.Slot → MuxByteMode → Option (List PublishedAluOp)) (wire : Observation) :
    Option (List PublishedAluOp) :=
  if wire.getLsbD 394 then
    let i := emittedRecord wire
    (muxByteMode (i.imm.setWidth 4)).bind (emit i)
  else none

def publishedMux1 : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat) (swap : Bool)
    (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) (index : BitVec 2),
  let actual := mux1WireDispatch
    (cMux1Slot host abi exit site swap s {o with nextGroup := cStop (templateBits low) index})
    (bundleMUX1 low high ip index)
  let expected := mux1WireDispatch
    (mux1Slot abi exit site swap s {o with nextGroup := templateAddStop (templateBits low) index})
    (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit mux1Encoding low high ip index)
  actual = expected ∧
    (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit mux1Encoding low high index →
      actual.isSome = true)

theorem mux1WireImmediate (unit : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    ((emittedRecord (aRecord mux1Encoding unit raw ip (index.zeroExtend 8))).imm.setWidth 4) =
      raw.extractLsb' 20 4 := by
  dsimp only [emittedRecord, projectedADD, mux1Encoding, aRecord, aRecordTail, aImm]
  bv_decide

theorem mux1BundlePublication : publishedMux1 := by
  intro host abi exit site swap s o low high ip index
  obtain ⟨equalWire, present⟩ := MUX1_complete low high ip index
  rw [show aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit mux1Encoding low high ip index =
    bundleMUX1 low high ip index from equalWire.symm]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    mux1Encoding low high index
  · have live := present.mpr admitted
    have stop := emittedStop_matches (templateBits low) index admitted.1
    have wireMode : ((emittedRecord (bundleMUX1 low high ip index)).imm.setWidth 4) =
        (slotBits low high index).extractLsb' 20 4 := by
      rw [equalWire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [mux1Encoding] at unit bits
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits)]
      exact mux1WireImmediate (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
        (templateBits low) index) (slotBits low high index) ip index
    have assigned : mux1Type (slotBits low high index) := admitted.2.2.2.2.2.2.2
    have total := muxByteModeTotal ((slotBits low high index).extractLsb' 20 4) assigned
    let i := emittedRecord (bundleMUX1 low high ip index)
    have flags : i.malformed = false ∧ i.illegalPlacement = false ∧
        i.reservedField = false ∧ i.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    have eq (mode : MuxByteMode) :=
      mux1SlotPublication host abi exit site swap s
        {o with nextGroup := templateAddStop (templateBits low) index} i mode flags
    simp only [mux1WireDispatch, live, if_true, stop]
    change ((muxByteMode (i.imm.setWidth 4)).bind _) = _ ∧
      (_ → ((muxByteMode (i.imm.setWidth 4)).bind _).isSome = true)
    cases mode : muxByteMode (i.imm.setWidth 4) with
    | none =>
      have noMode : muxByteMode ((emittedRecord (bundleMUX1 low high ip index)).imm.setWidth 4) =
          none := mode
      rw [← wireMode, noMode] at total
      contradiction
    | some selected =>
      refine ⟨eq selected, fun _ => ?_⟩
      change (cMux1Slot host abi exit site swap s
        {o with nextGroup := templateAddStop (templateBits low) index} i selected).isSome = true
      rw [eq selected]
      exact unarySlotTotal _ _ _ _ _ _ _
  · have dead : (bundleMUX1 low high ip index).getLsbD 394 = false := by
      cases live : (bundleMUX1 low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [mux1WireDispatch, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

end IA64Simd.Emission
