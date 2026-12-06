/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionNative

open FullDecodeSpec FullDecodeImplementation
open IA64Add
open IA64Tcg

set_option maxRecDepth 16384
set_option maxHeartbeats 2000000

def psadFormat : Form := .iMajorSeven .i2 0 2 3 (some 2)

def psadInstruction : Alu := ⟨fun x y _ => FunctionSpec.sad1 x y, true, true⟩

def psadData (s : State α) (i : IA64Tcg.Slot) (facts : Facts) : State α :=
  if i.dst = 0 then s
  else sourceCommit s facts i.dst
    (FunctionImplementation.cHelper_simd_psad1 (SDM.value s i.r2) (SDM.value s i.r3))
    (sourcePair s facts i.dst i.r2 i.r3)

private theorem qualifiedTarget (s : State α) (i : IA64Tcg.Slot) (facts : Facts)
    (ready : prepareProjected s i facts = .execute) : i.dst ≠ 0 := by
  intro zero
  unfold prepareProjected at ready
  have blocked : sourceFrame s i facts = false := by simp [sourceFrame, zero]
  split at ready <;> try contradiction
  split at ready <;> try contradiction
  split at ready <;> try contradiction
  split at ready <;> try contradiction
  split at ready <;> try contradiction
  simp [blocked] at ready

theorem psadData_matches (s : State α) (i : IA64Tcg.Slot) (facts : Facts)
    (sound : Sound s i facts) :
    finish s i (prepareProjected s i facts) (fun state insn => psadData state insn facts) =
      sdStep s i psadInstruction := by
  apply compose _ _ _ (fun state insn => prepareProjected state insn facts)
  · exact prepareProjected_eq _ _ _ sound
  · intro ready
    simp [psadData, qualifiedTarget s i facts ready, FunctionImplementation.cHelper_simd_psad1,
      FunctionImplementation.sad1_matches, sourcePair_eq s i facts i.dst i.r2 i.r3 sound,
      sourceCommit_eq _ i _ _ _ _ sound, SDM.operate, psadInstruction, IA64Integer.SDM.sourceNaT]

def selectedPsad (low high ip : Word) (index : BitVec 2) : Prop :=
  (bundlePSAD1 low high ip index).getLsbD 394 = true

def sdmPsadRecord (low high ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  decodedBySDM ((slotBits low high index).zeroExtend 64) ip (Fin.ofNat' 3 index.toNat)

set_option maxHeartbeats 0 in
private theorem sadWireRecord (u : UnitCode) (raw : FullDecodeSpec.Slot) (ip : Word)
    (index : BitVec 2) :
    projectedADD (aRecord psadFormat u raw ip (index.zeroExtend 8)) =
      decodedBySDM (raw.zeroExtend 64) ip (Fin.ofNat' 3 index.toNat) := by

  have qr : aQualifier psadFormat raw = reg raw 0 6 := rfl
  have rr1 : aR1 psadFormat raw = reg raw 6 7 := rfl
  have rr2 : aR2 psadFormat raw = reg raw 13 7 := rfl
  have rr3 : aR3 psadFormat raw = reg raw 20 7 := rfl
  simp only [aRecord, qr, rr1, rr2, rr3]
  generalize aRecordTail psadFormat raw = tail
  let wire := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
    reg raw 0 6 ++ reg raw 6 7 ++ reg raw 13 7 ++ reg raw 20 7 ++ tail
  change projectedADD wire = _
  have dst : wire.extractLsb' 210 7 = (raw.zeroExtend 64).extractLsb' 6 7 := by
    unfold wire reg
    bv_decide
  have left : wire.extractLsb' 202 7 = (raw.zeroExtend 64).extractLsb' 13 7 := by
    unfold wire reg
    bv_decide
  have right : wire.extractLsb' 194 7 = (raw.zeroExtend 64).extractLsb' 20 7 := by
    unfold wire reg
    bv_decide
  have qp : wire.extractLsb' 218 6 = (raw.zeroExtend 64).extractLsb' 0 6 := by
    unfold wire reg
    bv_decide
  have location : wire.extractLsb' 234 64 = ip := by
    unfold wire
    bv_decide
  have rawBits : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    unfold wire
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    unfold wire
    bv_decide
  simp only [projectedADD, decodedBySDM, registerField, wireRI, dst, left, right, qp,
    location, rawBits, ri]

theorem decodedPsad_matches (low high ip : Word) (index : BitVec 2)
    (selected : selectedPsad low high ip index) :
    projectedADD (bundlePSAD1 low high ip index) = sdmPsadRecord low high ip index := by
  have rule := PSAD1_complete low high ip index
  obtain ⟨valid, inRange, unit, ext⟩ := rule.2.mp selected
  rw [rule.1]
  simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro unit ext),
             sdmPsadRecord]
  exact sadWireRecord _ _ _ _

def sourcePsadSlot (low high ip : Word) (index : BitVec 2) (s : Joined α) (facts : Facts)
    (ctx : Context) : Boundary α :=
  let i := projectedADD (bundlePSAD1 low high ip index)
  emittedSlot s i (finish s.data i (prepareProjected s.data i facts)
    (fun state insn => psadData state insn facts))
    { ctx with stopAfter := cStop (templateBits low) index }

def sdmPsadSlot (low high ip : Word) (index : BitVec 2) (s : Joined α)
    (ctx : Context) : Boundary α :=
  let i := sdmPsadRecord low high ip index
  referenceSlot s i (sdStep s.data i psadInstruction)
    { ctx with stopAfter := templateAddStop (templateBits low) index }

theorem psadSlot_matches (low high ip : Word) (index : BitVec 2) (s : Joined α)
    (facts : Facts) (ctx : Context)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      psadFormat low high index)
    (sound : Sound s.data (sdmPsadRecord low high ip index) facts)
    (_defined : SDM.definedSources s.data (sdmPsadRecord low high ip index) psadInstruction)
    (entry : EntryFacts s (sdmPsadRecord low high ip index)
      { ctx with stopAfter := templateAddStop (templateBits low) index }) :
    selectedPsad low high ip index ∧
      sourcePsadSlot low high ip index s facts ctx =
        sdmPsadSlot low high ip index s ctx := by
  have selected : selectedPsad low high ip index :=
    (PSAD1_complete low high ip index).2.mpr encoding
  have record := decodedPsad_matches low high ip index selected
  have stop := emittedStop_matches (templateBits low) index encoding.1
  refine ⟨selected, ?_⟩
  unfold sourcePsadSlot sdmPsadSlot
  simp only [record, stop, psadData_matches _ _ _ sound]
  exact emittedSlot_eq _ _ _ _ entry

end FunctionNative
