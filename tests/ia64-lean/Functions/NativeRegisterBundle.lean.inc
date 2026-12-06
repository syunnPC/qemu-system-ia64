/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace NativeBranchRead

open FullDecodeSpec FullDecodeImplementation
open IA64Add (Joined Context Boundary EntryFacts)
set_option maxRecDepth 16384
set_option maxHeartbeats 2000000

abbrev Branches := Fin 8 → Word

structure Instruction where
  slot : IA64Tcg.Slot
  branch : Fin 8

def projected (wire : Observation) : Instruction :=
  ⟨IA64Add.projectedADD wire, (wire.extractLsb' 202 3).toFin⟩

def sdmRecord (raw : Slot) (ip : Word) (index : BitVec 2) : Instruction :=
  ⟨⟨(raw.extractLsb' 6 7).toFin, (raw.extractLsb' 13 3).zeroExtend 7 |>.toFin,
    0, (raw.extractLsb' 0 6).toFin, 0, ip, Fin.ofNat' 3 index.toNat,
    raw.zeroExtend 64, false, false, false, false⟩,
    (raw.extractLsb' 13 3).toFin⟩

def selected (low high ip : Word) (index : BitVec 2) : Prop :=
  (bundleMOV_BRGR low high ip index).getLsbD 394 = true

-- SDM Vol. 3 I22 instruction row and the ordinary bundle template.
def sdmEncoding (low high : Word) (index : BitVec 2) : Prop :=
  let code := templateBits low
  let raw := slotBits low high index
  validTemplate code = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index = iUnit ∧
    raw.extractLsb' 37 4 = 0 ∧ raw.extractLsb' 33 3 = 0 ∧ raw.extractLsb' 27 6 = 0x31

theorem selected_iff (low high ip : Word) (index : BitVec 2) :
    selected low high ip index ↔ sdmEncoding low high index := by
  exact (MOV_BRGR_complete low high ip index).2

theorem wireFields (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    projected (aRecord (.iMisc .fromBranch) u raw ip (index.zeroExtend 8)) =
      sdmRecord raw ip index := by
  let wire := aRecord (.iMisc .fromBranch) u raw ip (index.zeroExtend 8)
  have dst : wire.extractLsb' 210 7 = raw.extractLsb' 6 7 := by
    unfold wire aRecord
    dsimp [aR1, reg]
    bv_decide
  have source : wire.extractLsb' 202 7 = (raw.extractLsb' 13 3).zeroExtend 7 := by
    unfold wire aRecord
    dsimp [aR2, reg]
    bv_decide
  have padding : wire.extractLsb' 194 7 = 0#7 := by
    unfold wire aRecord
    dsimp [aR3]
    bv_decide
  have branch : wire.extractLsb' 202 3 = raw.extractLsb' 13 3 := by
    unfold wire aRecord
    dsimp [aR2, reg]
    bv_decide
  have qp : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    unfold wire aRecord
    dsimp [aQualifier, reg]
    bv_decide
  have address : wire.extractLsb' 234 64 = ip := by
    unfold wire aRecord
    bv_decide
  have rawbits : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    unfold wire aRecord
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    unfold wire aRecord
    bv_decide
  change projected wire = _
  simp [projected, sdmRecord, IA64Add.projectedADD, IA64Add.wireRI,
    dst, source, padding, branch, qp, address, rawbits, ri]

theorem decodedRecord_matches (low high ip : Word) (index : BitVec 2)
    (present : selected low high ip index) :
    projected (bundleMOV_BRGR low high ip index) = sdmRecord (slotBits low high index) ip index := by
  have contract := MOV_BRGR_complete low high ip index
  obtain ⟨valid, inRange, unit, encoding⟩ := contract.2.mp present
  rw [contract.1]
  simp only [aBundle, if_pos (And.intro valid inRange), aOpcode,
    if_pos (And.intro unit encoding), wireFields]

-- Common GR write slice from ia64_gen_gr_write_nat_clear.
def sourceGrWrite (s : IA64Tcg.State α) (dst : IA64Tcg.Reg) (facts : IA64Tcg.Facts)
    (value : Word) : IA64Tcg.State α :=
  let body := IA64Tcg.sourceCommit s facts dst value false
  if IA64Tcg.sourceKnownNat facts dst = some false
  then { body with natWord := s.natWord } else body

theorem sourceGrWrite_matches (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts)
    (value : Word) (sound : IA64Tcg.Sound s i facts)
    (valid : IA64Tcg.SDM.legalTarget s i.dst = true) :
    sourceGrWrite s i.dst facts value = IA64Tcg.SDM.commit s i.dst value false := by
  unfold sourceGrWrite
  simp only [IA64Tcg.sourceCommit_eq _ _ _ _ _ _ sound]
  by_cases elide : IA64Tcg.sourceKnownNat facts i.dst = some false
  · rw [if_pos elide]
    have nonzero : i.dst ≠ 0 := by
      intro zero
      simp [IA64Tcg.SDM.legalTarget, zero] at valid
    have fact : facts.nat i.dst = some false := by
      simpa [IA64Tcg.sourceKnownNat, nonzero] using elide
    have clear := sound.2.1 i.dst false fact
    have clearBit :
        (((s.natWord (IA64Tcg.wordIndex i.dst) >>> IA64Tcg.bitIndex i.dst) &&& 1#64) != 0) = false := by
      simpa [IA64Tcg.SDM.nat, nonzero] using clear
    have range : IA64Tcg.bitIndex i.dst < 64#64 := by
      rw [BitVec.lt_def]
      simp only [IA64Tcg.bitIndex, BitVec.toNat_ofNat]
      have lt : i.dst.val % 64 < 64 := Nat.mod_lt _ (by decide)
      rwa [Nat.mod_eq_of_lt (by omega : i.dst.val % 64 < 2 ^ 64)]
    have identical := IA64Tcg.replacePackedBit (s.natWord (IA64Tcg.wordIndex i.dst))
      (IA64Tcg.bitIndex i.dst) range
    rw [clearBit] at identical
    simp [IA64Tcg.SDM.commit, identical, IA64Tcg.updateSelf]
  · rw [if_neg elide]

def sourceBrValue (s : IA64Tcg.State Branches) (i : Instruction) : Word :=
  s.other (Fin.ofNat' 8 (NativeRegisters.cBrIndex i.branch.val))

theorem sourceBrValue_matches (s : IA64Tcg.State Branches) (i : Instruction) :
    sourceBrValue s i = s.other i.branch := by
  unfold sourceBrValue
  rw [NativeRegisters.brIndex_matches]
  have same : Fin.ofNat' 8 i.branch.val = i.branch := by
    apply Fin.ext
    exact Nat.mod_eq_of_lt i.branch.isLt
  rw [same]

def emittedReadData (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts)
    (value : Word) : IA64Tcg.Outcome α :=
  IA64Tcg.finish s i (IA64Tcg.prepareProjected s i f) (fun _ _ => sourceGrWrite s i.dst f value)

def sdmReadData (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (value : Word) : IA64Tcg.Outcome α :=
  if !IA64Tcg.SDM.qualified s i.qp then .nullified s
  else if !IA64Tcg.SDM.legalTarget s i.dst then .fault .illegal i.ip i.ri i.raw s
  else .committed (IA64Tcg.SDM.commit s i.dst value false)

theorem emittedReadData_matches (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts)
    (value : Word) (sound : IA64Tcg.Sound s i f)
    (clean : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false) :
    emittedReadData s i f value = sdmReadData s i value := by
  unfold emittedReadData sdmReadData
  rw [IA64Tcg.prepareProjected_eq s i f sound]
  cases qp : IA64Tcg.SDM.qualified s i.qp <;>
    cases target : IA64Tcg.SDM.legalTarget s i.dst <;>
    simp [IA64Tcg.finish, IA64Tcg.SDM.prepare, clean.1, clean.2.1, clean.2.2.1,
      clean.2.2.2, qp, target]
  exact sourceGrWrite_matches s i f value sound target

-- Both move-to-GR opcodes have CLEAR NaT policy and preserve the other
-- predicate, frame and dirty cache entries. The result value is irrelevant to
-- that cache transition.
def readFlow (flow : IA64Tcg.Flow) (i : IA64Tcg.Slot) : IA64Tcg.Flow :=
  IA64Tcg.nextFlow flow ⟨fun _ _ _ => 0, false, false⟩ i

theorem readFlowPreservesFacts (s t : IA64Tcg.State α) (i : IA64Tcg.Slot) (flow : IA64Tcg.Flow)
    (v : Word) (before : IA64Tcg.Flow.Sound s flow)
    (reached : IA64Tcg.Reaches (sdmReadData s i v) t) :
    IA64Tcg.Flow.Sound t (readFlow flow i) := by
  let op : IA64Tcg.Alu := ⟨fun _ _ _ => v, false, false⟩
  have state : t = IA64Tcg.nextState s i op := by
    cases q : IA64Tcg.SDM.qualified s i.qp
    · simp [IA64Tcg.Reaches, sdmReadData, q] at reached
      simpa [IA64Tcg.nextState, q] using reached.symm
    · cases dest : IA64Tcg.SDM.legalTarget s i.dst
      · simp [IA64Tcg.Reaches, sdmReadData, q, dest] at reached
      · simp [IA64Tcg.Reaches, sdmReadData, q, dest] at reached
        simpa [IA64Tcg.nextState, q, op, IA64Tcg.SDM.operate,
          IA64Integer.SDM.sourceNaT] using reached.symm
  have legal : IA64Tcg.SDM.qualified s i.qp = true → IA64Tcg.SDM.legalTarget s i.dst = true := by
    intro taken
    cases dest : IA64Tcg.SDM.legalTarget s i.dst
    · simp [IA64Tcg.Reaches, sdmReadData, taken, dest] at reached
    · rfl
  rw [state]
  exact IA64Tcg.stepPreservesFacts s i op flow before legal

def emittedData (s : IA64Tcg.State Branches) (i : Instruction) (f : IA64Tcg.Facts) :
    IA64Tcg.Outcome Branches :=
  emittedReadData s i.slot f (sourceBrValue s i)

-- SDM Vol. 3 I22. The source BR holds a full 64-bit value.
def sdmData (s : IA64Tcg.State Branches) (i : Instruction) : IA64Tcg.Outcome Branches :=
  sdmReadData s i.slot (s.other i.branch)

theorem emittedData_matches (s : IA64Tcg.State Branches) (raw : Slot) (ip : Word) (index : BitVec 2)
    (f : IA64Tcg.Facts) (sound : IA64Tcg.Sound s (sdmRecord raw ip index).slot f) :
    emittedData s (sdmRecord raw ip index) f = sdmData s (sdmRecord raw ip index) := by
  unfold emittedData sdmData
  rw [sourceBrValue_matches]
  exact emittedReadData_matches _ _ _ _ sound ⟨rfl, rfl, rfl, rfl⟩

def emittedBundle (low high ip : Word) (index : BitVec 2) (s : Joined Branches)
    (facts : IA64Tcg.Facts) (c : Context) : Boundary Branches :=
  let i := projected (bundleMOV_BRGR low high ip index)
  let stop := cStop (templateBits low) index
  IA64Add.emittedSlot s i.slot (emittedData s.data i facts) {c with stopAfter := stop}

def sdmBundle (low high ip : Word) (index : BitVec 2) (s : Joined Branches) (c : Context) :
    Boundary Branches :=
  let i := sdmRecord (slotBits low high index) ip index
  let stop := IA64Add.templateAddStop (templateBits low) index
  IA64Add.referenceSlot s i.slot (sdmData s.data i) {c with stopAfter := stop}

theorem bundle_matches (low high ip : Word) (index : BitVec 2) (s : Joined Branches)
    (facts : IA64Tcg.Facts) (c : Context)
    (encoding : sdmEncoding low high index)
    (sound : IA64Tcg.Sound s.data (projected (bundleMOV_BRGR low high ip index)).slot facts)
    (entry : EntryFacts s (projected (bundleMOV_BRGR low high ip index)).slot
      {c with stopAfter := cStop (templateBits low) index}) :
    emittedBundle low high ip index s facts c = sdmBundle low high ip index s c := by
  have present := (selected_iff low high ip index).mpr encoding
  have fields := decodedRecord_matches _ _ _ _ present
  have valid := ((MOV_BRGR_complete low high ip index).2.mp present).1
  have stop := IA64Add.emittedStop_matches (templateBits low) index valid
  rw [fields] at sound entry
  rw [stop] at entry
  simp only [emittedBundle, sdmBundle, fields, stop, emittedData_matches _ _ _ _ _ sound,
    IA64Add.emittedSlot_eq _ _ _ _ entry]

end NativeBranchRead

namespace NativePredicateRead

open FullDecodeSpec FullDecodeImplementation
open IA64Add (Joined Context Boundary EntryFacts)
set_option maxRecDepth 16384
set_option maxHeartbeats 2000000

-- The auxiliary state is CFM.rrb.pr. The PR fields are the logical view.
abbrev RenameBase := Nat

def projected (wire : Observation) : IA64Tcg.Slot := IA64Add.projectedADD wire

def sdmRecord (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  (NativeBranchRead.sdmRecord raw ip index).slot

def sdmEncoding (low high : Word) (index : BitVec 2) : Prop :=
  let code := templateBits low
  let raw := slotBits low high index
  validTemplate code = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index = iUnit ∧
    raw.extractLsb' 37 4 = 0 ∧ raw.extractLsb' 33 3 = 0 ∧ raw.extractLsb' 27 6 = 0x33

theorem decodedRecord_matches (low high ip : Word) (index : BitVec 2)
    (encoding : sdmEncoding low high index) :
    projected (bundleMOV_PRGR low high ip index) = sdmRecord (slotBits low high index) ip index := by
  have contract := MOV_PRGR_complete low high ip index
  obtain ⟨valid, inRange, unit, ext₀, ext₁, ext₂⟩ := encoding
  have ext : aEncoding (.iMisc .fromPredicates) (slotBits low high index) :=
    ⟨ext₀, ext₁, ext₂⟩
  have form : formUnit mUnit iUnit bUnit fUnit (.iMisc .fromPredicates)
        (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index)
        (slotBits low high index) := unit
  have fields (u : UnitCode) (raw : Slot) (index : BitVec 2) :
      aRecord (.iMisc .fromPredicates) u raw ip (index.zeroExtend 8) =
      aRecord (.iMisc .fromBranch) u raw ip (index.zeroExtend 8) := by
    rfl
  rw [contract.1]
  simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro form ext), fields]
  exact congrArg NativeBranchRead.Instruction.slot (NativeBranchRead.wireFields _ _ _ _)

def logicalPr (s : IA64Tcg.State RenameBase) (i : Nat) : Word :=
  if s.pr (Fin.ofNat' 64 i) then 1 else 0

def packReference (bits : Nat → Bool) : Word :=
  (BitVec.ofBoolListLE ((List.range 64).map bits)).cast (by simp)

theorem packReference_get (bits : Nat → Bool) (i : Nat) (hi : i < 64) :
    (packReference bits).getLsbD i = bits i := by
  simp only [packReference, BitVec.getLsbD_cast, BitVec.getLsb_ofBoolListLE, List.getD_eq_getElem?_getD]
  have bound : i < ((List.range 64).map bits).length := by simpa using hi
  rw [List.getElem?_eq_getElem bound, List.getElem_map, List.getElem_range]
  rfl

-- SDM Vol. 3 I25. The operation packs physical predicates despite the
-- current logical numbering, and always supplies one in bit zero.
def sdmValue (s : IA64Tcg.State RenameBase) : Word :=
  packReference fun i =>
    i == 0 || s.pr (Fin.ofNat' 64 (NativeRegisters.physToVirt i s.other))

theorem helperValue_matches (s : IA64Tcg.State RenameBase) :
    NativeRegisters.readPr (logicalPr s) s.other = sdmValue s := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  rw [NativeRegisters.readPr_matches _ _ _ hi, sdmValue, packReference_get _ _ hi]
  unfold logicalPr
  cases p : s.pr (Fin.ofNat' 64 (NativeRegisters.physToVirt i s.other)) <;>
    by_cases zero : i = 0 <;> simp [p, zero, beq_iff_eq]

def emittedData (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts) :
    IA64Tcg.Outcome RenameBase :=
  NativeBranchRead.emittedReadData s i facts (NativeRegisters.readPr (logicalPr s) s.other)

def sdmData (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) : IA64Tcg.Outcome RenameBase :=
  NativeBranchRead.sdmReadData s i (sdmValue s)

theorem emittedData_matches (s : IA64Tcg.State RenameBase) (raw : Slot) (ip : Word)
    (index : BitVec 2) (f : IA64Tcg.Facts)
    (sound : IA64Tcg.Sound s (sdmRecord raw ip index) f) :
    emittedData s (sdmRecord raw ip index) f = sdmData s (sdmRecord raw ip index) := by
  unfold emittedData sdmData
  rw [helperValue_matches]
  exact NativeBranchRead.emittedReadData_matches _ _ _ _ sound ⟨rfl, rfl, rfl, rfl⟩

def emittedBundle (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
    (facts : IA64Tcg.Facts) (c : Context) : Boundary RenameBase :=
  let i := projected (bundleMOV_PRGR low high ip index)
  let stop := cStop (templateBits low) index
  IA64Add.emittedSlot s i (emittedData s.data i facts) {c with stopAfter := stop}

def sdmBundle (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase) (c : Context) :
    Boundary RenameBase :=
  let i := sdmRecord (slotBits low high index) ip index
  let stop := IA64Add.templateAddStop (templateBits low) index
  IA64Add.referenceSlot s i (sdmData s.data i) {c with stopAfter := stop}

theorem bundle_matches (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
    (facts : IA64Tcg.Facts) (c : Context) (encoding : sdmEncoding low high index)
    (sound : IA64Tcg.Sound s.data (projected (bundleMOV_PRGR low high ip index)) facts)
    (entry : EntryFacts s (projected (bundleMOV_PRGR low high ip index))
      {c with stopAfter := cStop (templateBits low) index}) :
    emittedBundle low high ip index s facts c = sdmBundle low high ip index s c := by
  have fields := decodedRecord_matches low high ip index encoding
  have stop := IA64Add.emittedStop_matches (templateBits low) index encoding.1
  rw [fields] at sound entry
  rw [stop] at entry
  simp only [emittedBundle, sdmBundle, fields, stop, emittedData_matches _ _ _ _ _ sound,
    IA64Add.emittedSlot_eq _ _ _ _ entry]

end NativePredicateRead

namespace NativePredicateRotate

open FullDecodeSpec FullDecodeImplementation
open IA64Add (Joined Context Boundary EntryFacts)
open NativePredicateRead (RenameBase logicalPr)
set_option maxRecDepth 16384
set_option maxHeartbeats 2000000

def projected (wire : Observation) : IA64Tcg.Slot :=
  { IA64Add.projectedADD wire with imm := wire.extractLsb' 82 64 }

def sdmImmediate (raw : Slot) : Word :=
  (raw.extractLsb' 36 1 ++ raw.extractLsb' 6 27 ++ 0#16).signExtend 64

def sdmRecord (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  ⟨0, 0, 0, (raw.extractLsb' 0 6).toFin, sdmImmediate raw, ip, Fin.ofNat' 3 index.toNat,
    raw.zeroExtend 64, false, false, false, false⟩

def sdmEncoding (low high : Word) (index : BitVec 2) : Prop :=
  let code := templateBits low
  let raw := slotBits low high index
  validTemplate code = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index = iUnit ∧
    raw.extractLsb' 37 4 = 0 ∧ raw.extractLsb' 33 3 = 2

private theorem wireFields (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    projected (aRecord (.iMisc .rotatingPredicates) u raw ip (index.zeroExtend 8)) =
      sdmRecord raw ip index := by
  let wire := aRecord (.iMisc .rotatingPredicates) u raw ip (index.zeroExtend 8)
  have dst : wire.extractLsb' 210 7 = 0#7 := by
    dsimp [wire, aRecord, aR1]
    bv_decide
  have r2 : wire.extractLsb' 202 7 = 0#7 := by
    dsimp [wire, aRecord, aR2]
    bv_decide
  have r3 : wire.extractLsb' 194 7 = 0#7 := by
    dsimp [wire, aRecord, aR3]
    bv_decide
  have qp : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    dsimp [wire, aRecord, aQualifier, reg]
    bv_decide
  have imm : wire.extractLsb' 82 64 = sdmImmediate raw := by
    dsimp [wire, aRecord, aRecordTail, aImm, iMiscImm, sdmImmediate]
    bv_decide
  have address : wire.extractLsb' 234 64 = ip := by
    dsimp [wire, aRecord]
    bv_decide
  have rawbits : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp [wire, aRecord]
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    dsimp [wire, aRecord]
    bv_decide
  change projected wire = _
  simp [projected, sdmRecord, IA64Add.projectedADD, IA64Add.wireRI,
    dst, r2, r3, qp, imm, address, rawbits, ri]

theorem decodedRecord_matches (low high ip : Word) (index : BitVec 2)
    (encoding : sdmEncoding low high index) :
    projected (bundleMOV_PR_ROT_IMM low high ip index) = sdmRecord (slotBits low high index) ip index := by
  have contract := MOV_PR_ROT_IMM_complete low high ip index
  obtain ⟨valid, inRange, unit, ext₀, ext₁⟩ := encoding
  have ext : aEncoding (.iMisc .rotatingPredicates) (slotBits low high index) :=
    ⟨ext₀, ext₁⟩
  have form : formUnit mUnit iUnit bUnit fUnit (.iMisc .rotatingPredicates)
        (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index)
        (slotBits low high index) := unit
  rw [contract.1]
  simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro form ext), wireFields]

noncomputable def helperPrRot (s : IA64Tcg.State RenameBase) (v : Word) : NativeRegisters.Predicates :=
  Classical.choose (NativeRegisters.movePrRot_matches v s.other (logicalPr s)).1

noncomputable def emittedWrite (s : IA64Tcg.State RenameBase) (v : Word) : IA64Tcg.State RenameBase :=
  { s with pr := fun p => (helperPrRot s v p.val).getLsbD 0 }

-- SDM Vol. 3 I24 keeps the static predicates and replaces all 48 rotating bits.
def sdmWrite (s : IA64Tcg.State RenameBase) (v : Word) : IA64Tcg.State RenameBase :=
  { s with pr := fun p =>
    if p = 0 then true else if p.val < 16 then s.pr p
    else v.getLsbD (NativeRegisters.physicalIndex p.val s.other) }

theorem emittedWrite_matches (s : IA64Tcg.State RenameBase) (v : Word) :
    emittedWrite s v = sdmWrite s v := by
  have out := (NativeRegisters.movePrRot_matches v s.other (logicalPr s)).2
    (helperPrRot s v) (Classical.choose_spec (NativeRegisters.movePrRot_matches v s.other (logicalPr s)).1)
  unfold emittedWrite sdmWrite
  congr 1
  funext p
  rw [out p.val p.isLt]
  by_cases zero : p = 0
  · simp [zero]
  have nonzero : p.val ≠ 0 := fun eq => zero (Fin.ext eq)
  by_cases low : p.val < 16
  · have exactIndex : Fin.ofNat' 64 p.val = p := by
      apply Fin.ext
      exact Nat.mod_eq_of_lt p.isLt
    simp only [logicalPr, exactIndex, zero, nonzero, low, if_true, if_false]
    cases s.pr p <;> decide
  · rw [if_neg zero, if_neg nonzero, if_neg low, if_neg low, NativeRegisters.bit_eq]
    cases v.getLsbD (NativeRegisters.physicalIndex p.val s.other) <;> decide

noncomputable def emittedData (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts) :
    IA64Tcg.Outcome RenameBase :=
  if IA64Tcg.sourcePredicate s i facts then .committed (emittedWrite s i.imm) else .nullified s

def sdmData (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) : IA64Tcg.Outcome RenameBase :=
  if IA64Tcg.SDM.qualified s i.qp then .committed (sdmWrite s i.imm) else .nullified s

theorem emittedData_matches (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts)
    (sound : IA64Tcg.Sound s i facts) : emittedData s i facts = sdmData s i := by
  unfold emittedData sdmData
  rw [IA64Tcg.sourcePredicate_eq _ _ _ sound, emittedWrite_matches]

noncomputable def emittedBundle (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
    (facts : IA64Tcg.Facts) (c : Context) : Boundary RenameBase :=
  let i := projected (bundleMOV_PR_ROT_IMM low high ip index)
  let stop := cStop (templateBits low) index
  IA64Add.emittedSlot s i (emittedData s.data i facts) {c with stopAfter := stop}

def sdmBundle (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase) (c : Context) :
    Boundary RenameBase :=
  let i := sdmRecord (slotBits low high index) ip index
  let stop := IA64Add.templateAddStop (templateBits low) index
  IA64Add.referenceSlot s i (sdmData s.data i) {c with stopAfter := stop}

theorem bundle_matches (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
    (facts : IA64Tcg.Facts) (c : Context) (encoding : sdmEncoding low high index)
    (sound : IA64Tcg.Sound s.data (projected (bundleMOV_PR_ROT_IMM low high ip index)) facts)
    (entry : EntryFacts s (projected (bundleMOV_PR_ROT_IMM low high ip index))
      {c with stopAfter := cStop (templateBits low) index}) :
    emittedBundle low high ip index s facts c = sdmBundle low high ip index s c := by
  have fields := decodedRecord_matches low high ip index encoding
  have stop := IA64Add.emittedStop_matches (templateBits low) index encoding.1
  rw [fields] at sound entry
  rw [stop] at entry
  simp only [emittedBundle, sdmBundle, fields, stop, emittedData_matches _ _ _ sound,
    IA64Add.emittedSlot_eq _ _ _ _ entry]

end NativePredicateRotate

namespace NativeRegisterWrite

open FullDecodeSpec FullDecodeImplementation
open IA64Add (Joined Context Boundary)

-- The data path either retires, nullifies, or requests Register NaT
-- Consumption. The shared slot projection carries fault location/state.
inductive Data (α : Type) where
  | committed (state : IA64Tcg.State α)
  | nullified (state : IA64Tcg.State α)
  | natRequest

inductive Result (α : Type) where
  | slot (boundary : Boundary α)
  | natRequest (before : Joined α) (isrAccess ipAndSlot : Word)

def exposeNat (boundary : Boundary α) : Result α :=
  match boundary with
  | .fault before _ address _ => .natRequest before 0 (address.bundle ||| address.slot)
  | _ => .slot boundary

def atSlot (emit : Joined α → IA64Tcg.Slot → IA64Tcg.Outcome α → Context → Boundary α)
    (s : Joined α) (i : IA64Tcg.Slot) (d : Data α) (c : Context) : Result α :=
  match d with
  | .committed after => .slot (emit s i (.committed after) c)
  | .nullified before => .slot (emit s i (.nullified before) c)
  | .natRequest =>
    -- This is the fault slot/state projection. Expose the specific helper
    -- request and its arguments after the earlier debug check.
    exposeNat (emit s i (.fault .illegal i.ip i.ri i.raw s.data) c)

theorem atSlot_matches (s : Joined α) (i : IA64Tcg.Slot) (d : Data α) (c : Context)
    (entry : IA64Add.EntryFacts s i c) :
    atSlot (fun s i data c => IA64Add.emittedSlot s i data c) s i d c =
      atSlot (fun s i data c => IA64Add.referenceSlot s i data c) s i d c := by
  cases d <;> simp only [atSlot, IA64Add.emittedSlot_eq _ _ _ _ entry]

-- SDM Vol. 1 §4.1.1 leaves an out-of-frame source read undefined.
def sourceDefined (s : IA64Tcg.State α) (i : IA64Tcg.Slot) : Prop :=
  IA64Tcg.SDM.qualified s i.qp = true → i.dst.val < 32 + s.sof

theorem natRepresented (s : IA64Tcg.State α) (r : IA64Tcg.Reg) :
    IA64Tcg.SDM.nat s r =
      if r.val = 0 then false else NativeRegisters.cNatRead s.natWord r.val := by
  by_cases z : r = 0
  · subst r
    simp [IA64Tcg.SDM.nat]
  have nz : r.val ≠ 0 := fun e => z (Fin.ext e)
  have mod : r.val % 64 < 64 := Nat.mod_lt _ (by decide)
  unfold IA64Tcg.SDM.nat
  simp only [z, bne_iff_ne.mpr z, Bool.true_and, nz, if_false, IA64Tcg.wordIndex,
    NativeRegisters.cNatRead]
  change (NativeRegisters.bit (s.natWord (r.val / 64)) (IA64Tcg.bitIndex r).toNat != 0) = _
  rw [NativeRegisters.bit_eq, IA64Tcg.bitIndex, BitVec.toNat_ofNat,
    Nat.mod_eq_of_lt (by omega : r.val % 64 < 2 ^ 64)]
  cases (s.natWord (r.val / 64)).getLsbD (r.val % 64) <;> decide

theorem natFactBound (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts)
    (r : IA64Tcg.Reg) (sound : IA64Tcg.Sound s i f) :
    NativeRegisters.NatFactSound s.natWord r.val (IA64Tcg.sourceKnownNat f r) := by
  unfold NativeRegisters.NatFactSound
  rw [← natRepresented s r]
  constructor
  · intro known h
    have check := IA64Tcg.sourceNatInput_eq s i f r sound
    simpa [IA64Tcg.sourceNatInput, h] using check
  · intro zero
    have eq : r = 0 := Fin.ext zero
    simp [IA64Tcg.sourceKnownNat, eq]

theorem grRepresented (s : IA64Tcg.State α) (r : IA64Tcg.Reg) :
    NativeRegisters.grSrc (fun i => s.gr (Fin.ofNat' 128 i)) r.val = IA64Tcg.SDM.value s r := by
  have fit : Fin.ofNat' 128 r.val = r := Fin.ext (Nat.mod_eq_of_lt r.isLt)
  by_cases z : r = 0
  · simp [z, NativeRegisters.grSrc, IA64Tcg.SDM.value]
  · have nonzero : r.val ≠ 0 := fun eq => z (Fin.ext eq)
    simp [NativeRegisters.grSrc, IA64Tcg.SDM.value, z, nonzero, fit]

end NativeRegisterWrite

namespace NativePredicateWrite

open FullDecodeSpec FullDecodeImplementation
open IA64Add (Joined Context EntryFacts)
open NativePredicateRead (RenameBase logicalPr)
open NativeRegisterWrite (Data Result atSlot)
set_option maxRecDepth 16384
set_option maxHeartbeats 2000000

def projected (wire : Observation) : IA64Tcg.Slot :=
  { IA64Add.projectedADD wire with imm := wire.extractLsb' 82 64 }

def sdmRecord (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  -- The common destination field carries the source GR for this format.
  ⟨(raw.extractLsb' 13 7).toFin, 0, 0, (raw.extractLsb' 0 6).toFin, NativeRegisters.prMask17 raw,
    ip, Fin.ofNat' 3 index.toNat, raw.zeroExtend 64, false, false, false, false⟩

def sdmEncoding (low high : Word) (index : BitVec 2) : Prop :=
  let code := templateBits low
  let raw := slotBits low high index
  validTemplate code = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index = iUnit ∧
    raw.extractLsb' 37 4 = 0 ∧ raw.extractLsb' 33 3 = 3

private theorem wireFields (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    projected (aRecord (.iMisc .toPredicates) u raw ip (index.zeroExtend 8)) =
      sdmRecord raw ip index := by
  let wire := aRecord (.iMisc .toPredicates) u raw ip (index.zeroExtend 8)
  have dst : wire.extractLsb' 210 7 = raw.extractLsb' 13 7 := by
    dsimp [wire, aRecord, aR1, reg]
    bv_decide
  have r2 : wire.extractLsb' 202 7 = 0#7 := by
    dsimp [wire, aRecord, aR2]
    bv_decide
  have r3 : wire.extractLsb' 194 7 = 0#7 := by
    dsimp [wire, aRecord, aR3]
    bv_decide
  have qp : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    dsimp [wire, aRecord, aQualifier, reg]
    bv_decide
  have imm : wire.extractLsb' 82 64 = NativeRegisters.prMask17 raw := by
    dsimp [wire, aRecord, aRecordTail, aImm, iMiscImm, NativeRegisters.prMask17]
    bv_decide
  have address : wire.extractLsb' 234 64 = ip := by
    dsimp [wire, aRecord]
    bv_decide
  have rawbits : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp [wire, aRecord]
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    dsimp [wire, aRecord]
    bv_decide
  change projected wire = _
  simp [projected, sdmRecord, IA64Add.projectedADD, IA64Add.wireRI,
    dst, r2, r3, qp, imm, address, rawbits, ri]

theorem decodedRecord_matches (low high ip : Word) (index : BitVec 2)
    (encoding : sdmEncoding low high index) :
    projected (bundleMOV_GRPR low high ip index) = sdmRecord (slotBits low high index) ip index := by
  have contract := MOV_GRPR_complete low high ip index
  obtain ⟨valid, inRange, unit, ext₀, ext₁⟩ := encoding
  have ext : aEncoding (.iMisc .toPredicates) (slotBits low high index) :=
    ⟨ext₀, ext₁⟩
  have form : formUnit mUnit iUnit bUnit fUnit (.iMisc .toPredicates)
        (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index)
        (slotBits low high index) := unit
  rw [contract.1]
  simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro form ext), wireFields]

def trace (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts) :
    Option NativeRegisters.Predicates → Prop :=
  NativeRegisters.MoveToPr (fun i => s.gr (Fin.ofNat' 128 i)) s.natWord i.dst.val
    (IA64Tcg.sourceKnownNat f i.dst) i.imm s.other (logicalPr s)

theorem trace_exists (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts) :
    ∃ out, trace s i f out := by
  unfold trace NativeRegisters.MoveToPr
  split
  · exact ⟨none, rfl⟩
  split
  · obtain ⟨out, written⟩ := NativeRegisters.sparseWrite_total _ _ _ _
    exact ⟨_, out, written, rfl⟩
  · obtain ⟨out, written⟩ := (NativeRegisters.helperWrite_matches _ _ _ _).1
    exact ⟨_, out, written, rfl⟩

noncomputable def emittedWrite (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts) :
    Data RenameBase :=
  match Classical.choose (trace_exists s i f) with
  | some pr => .committed { s with pr := fun p => (pr p.val).getLsbD 0 }
  | none => .natRequest

-- SDM Vol. 3 I23. The NaT check precedes every PR write.
def sdmWrite (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) : Data RenameBase :=
  if IA64Tcg.SDM.nat s i.dst then .natRequest
  else .committed {
    s with pr := fun p =>
      if p = 0 then true
      else if i.imm.getLsbD (NativeRegisters.physicalIndex p.val s.other) then
        (IA64Tcg.SDM.value s i.dst).getLsbD (NativeRegisters.physicalIndex p.val s.other)
      else s.pr p }

theorem emittedWrite_matches (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts)
    (sound : IA64Tcg.Sound s i f) : emittedWrite s i f = sdmWrite s i := by
  have facts := NativeRegisterWrite.natFactBound s i f i.dst sound
  have related := (NativeRegisters.moveToPr_matches _ _ _ _ facts _ _ _).2
    (Classical.choose (trace_exists s i f)) (Classical.choose_spec (trace_exists s i f))
  have natEq : (i.dst.val ≠ 0 ∧ NativeRegisters.cNatRead s.natWord i.dst.val = true) ↔
      IA64Tcg.SDM.nat s i.dst = true := by
    rw [NativeRegisterWrite.natRepresented]
    by_cases z : i.dst.val = 0 <;> simp [z]
  have value := NativeRegisterWrite.grRepresented s i.dst
  unfold NativeRegisters.grSrc at value
  simp only [sdmWrite, emittedWrite]
  by_cases fails : IA64Tcg.SDM.nat s i.dst = true
  · rw [if_pos (natEq.mpr fails)] at related
    simp [fails, related]
  · rw [if_neg (fun c => fails (natEq.mp c))] at related
    obtain ⟨changed, eq, contents⟩ := related
    simp only [fails, if_false, eq, Data.committed.injEq]
    congr 1
    congr 1
    funext p
    rw [contents p.val p.isLt, value]
    by_cases z : p = 0
    · simp [z, NativeRegisters.writePrView]
    have nz : p.val ≠ 0 := fun e => z (Fin.ext e)
    have exactIndex : Fin.ofNat' 64 p.val = p := Fin.ext (Nat.mod_eq_of_lt p.isLt)
    simp only [z, nz, if_false, NativeRegisters.writePrView]
    split
    · rw [NativeRegisters.bit_eq]
      cases (IA64Tcg.SDM.value s i.dst).getLsbD (NativeRegisters.physicalIndex p.val s.other) <;> decide
    · simp only [logicalPr, exactIndex]
      cases s.pr p <;> decide

noncomputable def emittedData (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts) :
    Data RenameBase :=
  if IA64Tcg.sourcePredicate s i f then emittedWrite s i f else .nullified s

def sdmData (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) : Data RenameBase :=
  if IA64Tcg.SDM.qualified s i.qp then sdmWrite s i else .nullified s

theorem emittedData_matches (s : IA64Tcg.State RenameBase) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts)
    (sound : IA64Tcg.Sound s i f) : emittedData s i f = sdmData s i := by
  unfold emittedData sdmData
  rw [IA64Tcg.sourcePredicate_eq _ _ _ sound, emittedWrite_matches _ _ _ sound]

noncomputable def emittedBundle (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
    (facts : IA64Tcg.Facts) (c : Context) : Result RenameBase :=
  let i := projected (bundleMOV_GRPR low high ip index)
  let stop := cStop (templateBits low) index
  atSlot (fun s i data c => IA64Add.emittedSlot s i data c) s i (emittedData s.data i facts)
    {c with stopAfter := stop}

def sdmBundle (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase) (c : Context) :
    Result RenameBase :=
  let i := sdmRecord (slotBits low high index) ip index
  let stop := IA64Add.templateAddStop (templateBits low) index
  atSlot (fun s i data c => IA64Add.referenceSlot s i data c) s i (sdmData s.data i)
    {c with stopAfter := stop}

theorem bundle_matches (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
    (facts : IA64Tcg.Facts) (c : Context) (encoding : sdmEncoding low high index)
    (_defined : NativeRegisterWrite.sourceDefined s.data (projected (bundleMOV_GRPR low high ip index)))
    (sound : IA64Tcg.Sound s.data (projected (bundleMOV_GRPR low high ip index)) facts)
    (entry : EntryFacts s (projected (bundleMOV_GRPR low high ip index))
      {c with stopAfter := cStop (templateBits low) index}) :
    emittedBundle low high ip index s facts c = sdmBundle low high ip index s c := by
  have fields := decodedRecord_matches low high ip index encoding
  have stop := IA64Add.emittedStop_matches (templateBits low) index encoding.1
  rw [fields] at sound entry
  rw [stop] at entry
  simp only [emittedBundle, sdmBundle, fields, stop, emittedData_matches _ _ _ sound,
    NativeRegisterWrite.atSlot_matches _ _ _ _ entry]

end NativePredicateWrite

namespace NativeBranchWrite

open FullDecodeSpec FullDecodeImplementation
open IA64Add (Joined Context EntryFacts)
open NativeBranchRead (Branches Instruction)
open NativeRegisterWrite (Data Result atSlot)
set_option maxRecDepth 16384
set_option maxHeartbeats 2000000

def projected (wire : Observation) : Instruction := NativeBranchRead.projected wire

def sdmRecord (raw : Slot) (ip : Word) (index : BitVec 2) : Instruction :=
  ⟨⟨(raw.extractLsb' 13 7).toFin, (raw.extractLsb' 6 3).zeroExtend 7 |>.toFin,
    0, (raw.extractLsb' 0 6).toFin, 0, ip, Fin.ofNat' 3 index.toNat,
    raw.zeroExtend 64, false, false, false, false⟩, (raw.extractLsb' 6 3).toFin⟩

def sdmEncoding (low high : Word) (index : BitVec 2) : Prop :=
  let code := templateBits low
  let raw := slotBits low high index
  validTemplate code = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index = iUnit ∧
    raw.extractLsb' 37 4 = 0 ∧ raw.extractLsb' 33 3 = 7

private theorem wireFields (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    projected (aRecord (.iMisc .toBranch) u raw ip (index.zeroExtend 8)) =
      sdmRecord raw ip index := by
  let wire := aRecord (.iMisc .toBranch) u raw ip (index.zeroExtend 8)
  have dst : wire.extractLsb' 210 7 = raw.extractLsb' 13 7 := by
    dsimp [wire, aRecord, aR1, reg]
    bv_decide
  have source : wire.extractLsb' 202 7 = (raw.extractLsb' 6 3).zeroExtend 7 := by
    dsimp [wire, aRecord, aR2, reg]
    bv_decide
  have padding : wire.extractLsb' 194 7 = 0#7 := by
    dsimp [wire, aRecord, aR3]
    bv_decide
  have branch : wire.extractLsb' 202 3 = raw.extractLsb' 6 3 := by
    dsimp [wire, aRecord, aR2, reg]
    bv_decide
  have qp : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    dsimp [wire, aRecord, aQualifier, reg]
    bv_decide
  have address : wire.extractLsb' 234 64 = ip := by
    dsimp [wire, aRecord]
    bv_decide
  have rawbits : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp [wire, aRecord]
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    dsimp [wire, aRecord]
    bv_decide
  change projected wire = _
  simp [projected, NativeBranchRead.projected, sdmRecord, IA64Add.projectedADD, IA64Add.wireRI,
    dst, source, padding, branch, qp, address, rawbits, ri]

theorem decodedRecord_matches (low high ip : Word) (index : BitVec 2)
    (encoding : sdmEncoding low high index) :
    projected (bundleMOV_GRBR low high ip index) = sdmRecord (slotBits low high index) ip index := by
  have contract := MOV_GRBR_complete low high ip index
  obtain ⟨valid, inRange, unit, ext₀, ext₁⟩ := encoding
  have ext : aEncoding (.iMisc .toBranch) (slotBits low high index) :=
    ⟨ext₀, ext₁⟩
  have form : formUnit mUnit iUnit bUnit fUnit (.iMisc .toBranch)
        (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index)
        (slotBits low high index) := unit
  rw [contract.1]
  simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro form ext), wireFields]

def emittedData (s : IA64Tcg.State Branches) (i : Instruction) (f : IA64Tcg.Facts) : Data Branches :=
  let destination := Fin.ofNat' 8 (NativeRegisters.cBrIndex i.branch.val)
  let value := NativeRegisters.grSrc (fun n => s.gr (Fin.ofNat' 128 n)) i.slot.dst.val
  if !IA64Tcg.sourcePredicate s i.slot f then .nullified s
  else if NativeRegisters.cNatCheck s.natWord i.slot.dst.val (IA64Tcg.sourceKnownNat f i.slot.dst)
    then .natRequest
  else .committed {s with other := IA64Tcg.update s.other destination value}

-- SDM Vol. 3 I21 moves the complete value and checks source NaT.
def sdmData (s : IA64Tcg.State Branches) (i : Instruction) : Data Branches :=
  if !IA64Tcg.SDM.qualified s i.slot.qp then .nullified s
  else if IA64Tcg.SDM.nat s i.slot.dst then .natRequest
  else .committed { s with other := IA64Tcg.update s.other i.branch (IA64Tcg.SDM.value s i.slot.dst) }

theorem emittedData_matches (s : IA64Tcg.State Branches) (i : Instruction) (f : IA64Tcg.Facts)
    (sound : IA64Tcg.Sound s i.slot f) : emittedData s i f = sdmData s i := by
  have nat := NativeRegisterWrite.natFactBound s i.slot f i.slot.dst sound
  have reg : Fin.ofNat' 8 (NativeRegisters.cBrIndex i.branch.val) = i.branch := by
    rw [NativeRegisters.brIndex_matches]
    exact Fin.ext (Nat.mod_eq_of_lt i.branch.isLt)
  simp only [emittedData, sdmData, IA64Tcg.sourcePredicate_eq _ _ _ sound, reg,
    NativeRegisters.registerNatCheck_matches _ _ _ nat, ← NativeRegisterWrite.natRepresented,
    NativeRegisterWrite.grRepresented]

def emittedBundle (low high ip : Word) (index : BitVec 2) (s : Joined Branches)
    (facts : IA64Tcg.Facts) (c : Context) : Result Branches :=
  let i := projected (bundleMOV_GRBR low high ip index)
  let stop := cStop (templateBits low) index
  atSlot (fun s i data c => IA64Add.emittedSlot s i data c) s i.slot (emittedData s.data i facts)
    {c with stopAfter := stop}

def sdmBundle (low high ip : Word) (index : BitVec 2) (s : Joined Branches) (c : Context) :
    Result Branches :=
  let i := sdmRecord (slotBits low high index) ip index
  let stop := IA64Add.templateAddStop (templateBits low) index
  atSlot (fun s i data c => IA64Add.referenceSlot s i data c) s i.slot (sdmData s.data i)
    {c with stopAfter := stop}

theorem bundle_matches (low high ip : Word) (index : BitVec 2) (s : Joined Branches)
    (facts : IA64Tcg.Facts) (c : Context) (encoding : sdmEncoding low high index)
    (_defined : NativeRegisterWrite.sourceDefined s.data (projected (bundleMOV_GRBR low high ip index)).slot)
    (sound : IA64Tcg.Sound s.data (projected (bundleMOV_GRBR low high ip index)).slot facts)
    (entry : EntryFacts s (projected (bundleMOV_GRBR low high ip index)).slot
      {c with stopAfter := cStop (templateBits low) index}) :
    emittedBundle low high ip index s facts c = sdmBundle low high ip index s c := by
  have fields := decodedRecord_matches low high ip index encoding
  have stop := IA64Add.emittedStop_matches (templateBits low) index encoding.1
  rw [fields] at sound entry
  rw [stop] at entry
  simp only [emittedBundle, sdmBundle, fields, stop, emittedData_matches _ _ _ sound,
    NativeRegisterWrite.atSlot_matches _ _ _ _ entry]

end NativeBranchWrite
