/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd

open FullDecodeSpec FullDecodeImplementation IA64Add IA64Tcg

set_option maxHeartbeats 2000000

-- Every instruction in this group reads the two GRs before committing the
-- destination value and the OR of their NaT bits.
def mediaBody (form : MediaForm) (s : IA64Tcg.State α) (i : IA64Tcg.Slot)
    (facts : Facts) : IA64Tcg.State α :=
  if i.dst = 0 then s
  else sourceCommit s facts i.dst (mediaTcgValue form (IA64Tcg.SDM.value s i.r2)
    (IA64Tcg.SDM.value s i.r3) i.imm) (sourcePair s facts i.dst i.r2 i.r3)

def mediaInstruction (form : MediaForm) : Alu :=
  ⟨mediaSdmValue form, true, true⟩

private theorem nonzeroTarget (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (facts : Facts)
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

theorem mediaBody_matches (form : MediaForm) (s : IA64Tcg.State α) (i : IA64Tcg.Slot)
    (facts : Facts) (sound : Sound s i facts)
    (valid : mediaImmediateValid form i.imm) :
    finish s i (prepareProjected s i facts) (fun state insn => mediaBody form state insn facts) =
      sdStep s i (mediaInstruction form) := by
  apply compose _ _ _ (fun state insn => prepareProjected state insn facts)
  · exact prepareProjected_eq _ _ _ sound
  · intro ready
    simp [mediaBody, nonzeroTarget s i facts ready, mediaValue_matches _ _ _ _ valid,
      sourcePair_eq s i facts i.dst i.r2 i.r3 sound, sourceCommit_eq _ i _ _ _ _ sound,
      IA64Tcg.SDM.operate, mediaInstruction, IA64Integer.SDM.sourceNaT]

def projectedMedia (form : MediaForm) (wire : Observation) : IA64Tcg.Slot :=
  { projectedADD wire with imm := if mediaUsesImmediate form then wire.extractLsb' 82 64 else 0 }

def sdmMediaImmediate (form : MediaForm) (raw : FullDecodeSpec.Slot) : Word :=
  match form with
  | .pavg1 | .pavg2 => (raw.extractLsb' 27 2 - 2).zeroExtend 64
  | .pmpysh2 | .pmpysh2_u =>
    let code := raw.extractLsb' 30 2
    if code = 0 then 0 else if code = 1 then 7 else if code = 2 then 15 else 16
  | _ => 0

private theorem sdmMediaImmediateValid (form : MediaForm) (raw : FullDecodeSpec.Slot) :
    mediaImmediateValid form (sdmMediaImmediate form raw) := by
  cases form <;> try trivial
  all_goals
    simp only [mediaImmediateValid, sdmMediaImmediate, PmpyShiftCount]
    split <;> try decide
    split <;> try decide
    split <;> decide

def sdmMediaRecord (form : MediaForm) (raw : FullDecodeSpec.Slot) (ip : Word)
    (index : BitVec 2) : IA64Tcg.Slot :=
  { decodedBySDM (raw.zeroExtend 64) ip (Fin.ofNat' 3 index.toNat) with
    imm := sdmMediaImmediate form raw }

private theorem mediaOperandFields (form : MediaForm) (raw : FullDecodeSpec.Slot) :
    aQualifier (mediaEncodingForm form) raw = reg raw 0 6 ∧
    aR1 (mediaEncodingForm form) raw = reg raw 6 7 ∧
    aR2 (mediaEncodingForm form) raw = reg raw 13 7 ∧
    aR3 (mediaEncodingForm form) raw = reg raw 20 7 := by
  cases form <;> exact ⟨rfl, rfl, rfl, rfl⟩

private theorem mediaWireFields (form : MediaForm) (u : UnitCode) (raw : FullDecodeSpec.Slot)
    (ip : Word) (index : BitVec 2) :
    projectedMedia form (aRecord (mediaEncodingForm form) u raw ip (index.zeroExtend 8)) =
      sdmMediaRecord form raw ip index := by
  obtain ⟨qpRaw, destRaw, leftRaw, rightRaw⟩ := mediaOperandFields form raw
  let wire := aRecord (mediaEncodingForm form) u raw ip (index.zeroExtend 8)
  have dest : wire.extractLsb' 210 7 = (raw.zeroExtend 64).extractLsb' 6 7 := by
    simp only [wire, aRecord, qpRaw, destRaw, leftRaw, rightRaw]
    generalize aRecordTail (mediaEncodingForm form) raw = tail
    unfold reg
    bv_decide
  have left : wire.extractLsb' 202 7 = (raw.zeroExtend 64).extractLsb' 13 7 := by
    simp only [wire, aRecord, qpRaw, destRaw, leftRaw, rightRaw]
    generalize aRecordTail (mediaEncodingForm form) raw = tail
    unfold reg
    bv_decide
  have right : wire.extractLsb' 194 7 = (raw.zeroExtend 64).extractLsb' 20 7 := by
    simp only [wire, aRecord, qpRaw, destRaw, leftRaw, rightRaw]
    generalize aRecordTail (mediaEncodingForm form) raw = tail
    unfold reg
    bv_decide
  have qp : wire.extractLsb' 218 6 = (raw.zeroExtend 64).extractLsb' 0 6 := by
    simp only [wire, aRecord, qpRaw, destRaw, leftRaw, rightRaw]
    generalize aRecordTail (mediaEncodingForm form) raw = tail
    unfold reg
    bv_decide
  have rawBits : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    unfold wire aRecord
    bv_decide
  have location : wire.extractLsb' 234 64 = ip := by
    unfold wire aRecord
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    unfold wire aRecord
    bv_decide
  have immediate (present : mediaUsesImmediate form = true) :
      wire.extractLsb' 82 64 = sdmMediaImmediate form raw := by
    have tail : wire.extractLsb' 82 64 =
        (aRecordTail (mediaEncodingForm form) raw).extractLsb' 82 64 := by
      unfold wire aRecord
      exact BitVec.extractLsb'_append_eq_of_lt (by decide)
    rw [tail]
    have known : form = .pavg1 ∨ form = .pavg2 ∨ form = .pmpysh2 ∨ form = .pmpysh2_u := by
      cases form <;> simp_all [mediaUsesImmediate]
    rcases known with rfl | rfl | rfl | rfl
    all_goals
      simp only [mediaEncodingForm, aRecordTail]
      generalize aPred _ raw 6 = p1
      generalize aPred _ raw 27 = p2
      generalize aBranchRegister _ raw true = b1
      generalize aBranchRegister _ raw false = b2
      generalize aStatusField _ raw = sf
      generalize aFpPrecision _ raw = prec
      generalize aPredUpdate _ raw = update
      generalize updateByRegister _ raw = ur
      generalize updateByImmediate _ raw = ui
      generalize memAcquire _ raw = ma
      generalize memRelease _ raw = mr
      generalize aUnc _ raw = unc
      generalize aClearP2 _ = clear
      generalize aCheckFp _ raw = chk
      generalize fpLoadAttributes _ raw = attr
      simp only [aImm, sdmMediaImmediate, multiplyShiftCount]
      try generalize (if raw.extractLsb' 30 2 = 0 then 0#64
        else if raw.extractLsb' 30 2 = 1 then 7#64
        else if raw.extractLsb' 30 2 = 2 then 15#64 else 16#64) = count
      bv_decide
  change projectedMedia form wire = _
  simp only [projectedMedia, sdmMediaRecord, projectedADD, decodedBySDM,
    registerField, wireRI, dest, left, right, qp, rawBits, location, ri]
  by_cases present : mediaUsesImmediate form = true
  · simp [present, immediate]
  · cases form <;> simp_all [mediaUsesImmediate, sdmMediaImmediate]

def mediaEncoding (form : MediaForm) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (mediaEncodingForm form)
    low high index

def sourceMediaSlot (form : MediaForm) (low high ip : Word) (index : BitVec 2)
    (s : Joined α) (facts : Facts) (ctx : Context) : Boundary α :=
  let i := projectedMedia form (mediaWire form low high ip index)
  emittedSlot s i (finish s.data i (prepareProjected s.data i facts)
    (fun state insn => mediaBody form state insn facts))
    {ctx with stopAfter := cStop (templateBits low) index}

def sdmMediaSlot (form : MediaForm) (low high ip : Word) (index : BitVec 2)
    (s : Joined α) (ctx : Context) : Boundary α :=
  let i := sdmMediaRecord form (slotBits low high index) ip index
  referenceSlot s i (sdStep s.data i (mediaInstruction form))
    {ctx with stopAfter := templateAddStop (templateBits low) index}

/-- Native forms with defined GR reads and the shared entry/fact invariants.
    The boundary is retirement or the first architectural helper request. -/
theorem mediaSlot_matches (form : MediaForm) (low high ip : Word) (index : BitVec 2)
    (s : Joined α) (facts : Facts) (ctx : Context) (encoding : mediaEncoding form low high index) :
    let i := sdmMediaRecord form (slotBits low high index) ip index
    Sound s.data i facts → IA64Tcg.SDM.definedSources s.data i (mediaInstruction form) →
    EntryFacts s i {ctx with stopAfter := templateAddStop (templateBits low) index} →
    (mediaWire form low high ip index).getLsbD 394 = true ∧
    sourceMediaSlot form low high ip index s facts ctx = sdmMediaSlot form low high ip index s ctx := by
  intro i sound _defined entry
  have contract := mediaWireContract form low high ip index
  have selected := contract.2.mpr encoding
  have record : projectedMedia form (mediaWire form low high ip index) = i := by
    rw [contract.1]
    obtain ⟨valid, bounded, unit, bits⟩ := encoding
    simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits)]
    exact mediaWireFields _ _ _ _ _
  have stop := emittedStop_matches (templateBits low) index encoding.1
  refine ⟨selected, ?_⟩
  unfold sourceMediaSlot sdmMediaSlot
  have valid : mediaImmediateValid form i.imm := sdmMediaImmediateValid _ _
  simp only [record, stop, mediaBody_matches _ _ _ _ sound valid]
  exact emittedSlot_eq _ _ _ _ entry

end IA64Simd
