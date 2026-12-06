/- SPDX-License-Identifier: GPL-2.0-or-later -/

open FullDecodeSpec FullDecodeImplementation
open IA64Add (Joined Context EntryFacts Boundary)
set_option maxRecDepth 16384

structure M50Operands where
  qualifier : BitVec 6
  destination : BitVec 3
  immediate : BitVec 16

-- SDM Update 248699-014 §4.4.8.3 and Table 4-80 at p.260.
def m50Operands (raw : Slot) : M50Operands :=
  ⟨raw.extractLsb' 0 6, raw.extractLsb' 23 3,
    raw.extractLsb' 36 1 ++ raw.extractLsb' 12 11 ++ raw.extractLsb' 6 4⟩

structure DahrPacket where
  slot : IA64Tcg.Slot
  stopAfter : Bool

-- The selected pre-9500 model executes this instruction as a nop. Its
-- architecturally observable projection retains raw, qp, slot and address.
-- The destination and immediate remain fields of the published encoding.
def noDataSlot (raw : Slot) (address : Word) (index : BitVec 2) (qp : BitVec 6) : IA64Tcg.Slot :=
  ⟨0, 0, 0, qp.toFin, 0, address, Fin.ofNat' 3 index.toNat,
    raw.zeroExtend 64, false, false, false, false⟩

def sdmDahrPacket (selector : Slot → Bool) (qualifier : Slot → BitVec 6)
    (low high address : Word) (index : BitVec 2) : Option DahrPacket :=
  let form := templateBits low
  let raw := slotBits low high index
  if validTemplate form = true ∧ index < 3 ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit form index = mUnit ∧
      selector raw = true then
    some ⟨noDataSlot raw address index (qualifier raw), IA64Add.templateAddStop form index⟩
  else none

def cDahrPacket (recognize : Slot → Word → BitVec 8 → BitVec 1)
    (low high address : Word) (index : BitVec 2) : Option DahrPacket :=
  let form := (cTemplate low).setWidth 5
  let raw := (cSlot low high index).setWidth 41
  if cDefined form = true ∧ index < 3 ∧ cUnit form index = mUnit ∧
      (recognize raw address (index.zeroExtend 8)).getLsbD 0 = true ∧
      cOrdinaryFixup form (cUnit form index) raw
        ((cSlot low high 1).setWidth 41) ((cSlot low high 2).setWidth 41)
        address (index.zeroExtend 8) = true then
    some ⟨noDataSlot raw address index (raw.extractLsb' 0 6), cStop form index⟩
  else none

-- M50 cannot be in either half of MLX. The checked ordinary fixup applies
-- to every selected slot, including M50 in slot zero of an MLX bundle.
theorem dahrOrdinarySlot (form : BitVec 5) (index : BitVec 2)
    (unit : cUnit form index = mUnit) : (form ≠ 4 ∧ form ≠ 5) ∨ index ≠ 1 := by
  rw [slotUnit_matches] at unit
  by_cases mlx : form = 4 ∨ form = 5
  · refine Or.inr ?_
    intro one
    have notM := noOrdinaryInPair (.mSystem 0 1 .toDahr) form index 0 mlx (Or.inl one)
    exact notM unit
  · simp_all

theorem dahrPacket_matches (low high address : Word) (index : BitVec 2)
    (recognize : Slot → Word → BitVec 8 → BitVec 1) (selector : Slot → Bool)
    (agrees : ∀ raw ip slot, (recognize raw ip slot).getLsbD 0 = selector raw) :
    cDahrPacket recognize low high address index = sdmDahrPacket selector (fun raw => raw.extractLsb' 0 6) low high address index := by
  have form : (cTemplate low).setWidth 5 = templateBits low := by
    rw [bundleTemplate_matches]
    simp
  have raw : (cSlot low high index).setWidth 41 = slotBits low high index := by
    rw [bundleSlot_matches]
    simp
  have stable : ∀ code, cUnit code index = mUnit →
      cOrdinaryFixup code (cUnit code index) ((cSlot low high index).setWidth 41)
        ((cSlot low high 1).setWidth 41) ((cSlot low high 2).setWidth 41)
        address (index.zeroExtend 8) = true := by
    intro code unit
    apply ordinaryFixup_matches
    rcases dahrOrdinarySlot code index unit with ordinary | nonL
    · exact Or.inl ordinary
    · apply Or.inr
      intro wide
      apply nonL
      bv_decide
  by_cases unit : cUnit (templateBits low) index = mUnit
  · have fixup := stable _ unit
    rw [raw] at fixup
    simp only [cDahrPacket, sdmDahrPacket, form, fixup, raw, definedTemplate_matches,
      agrees, true_and, and_true, ← slotUnit_matches]
    split
    · rename_i legal
      rw [IA64Add.emittedStop_matches _ _ legal.1]
    · rfl
  · simp [cDahrPacket, sdmDahrPacket, form, ← slotUnit_matches, unit]

def cM50Packet := cDahrPacket cM50HintNoop
def sdmM50Packet := sdmDahrPacket publishedM50 (fun raw => (m50Operands raw).qualifier)

theorem m50Packet_matches (low high address : Word) (index : BitVec 2) :
    cM50Packet low high address index = sdmM50Packet low high address index :=
  dahrPacket_matches _ _ _ _ _ _ m50MatchesOldModelNoopPath

def cM50Data (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts) :
    IA64Tcg.Outcome α :=
  if IA64Tcg.sourcePredicate s i f then .committed s else .nullified s

def sdmM50Data (_model : ConcreteCpu) (s : IA64Tcg.State α) (i : IA64Tcg.Slot) :
    IA64Tcg.Outcome α :=
  if IA64Tcg.SDM.qualified s i.qp then .committed s else .nullified s

-- The SDM destination and immediate are architecturally inactive on these
-- models. The selected hint uses the shared issue and retirement path with
-- both base-update guards disabled.
def cM50Boundary (s : Joined α) (f : IA64Tcg.Facts) (c : Context)
    (low high address : Word) (index : BitVec 2) : Option (Boundary α) :=
  (cM50Packet low high address index).map fun packet =>
    IA64Add.emittedSlot s packet.slot (cM50Data s.data packet.slot f)
      {c with stopAfter := packet.stopAfter}

def sdmM50Boundary (model : ConcreteCpu) (s : Joined α) (c : Context)
    (low high address : Word) (index : BitVec 2) : Option (Boundary α) :=
  (sdmM50Packet low high address index).map fun packet =>
    IA64Add.referenceSlot s packet.slot (sdmM50Data model s.data packet.slot)
      {c with stopAfter := packet.stopAfter}

theorem m50_form (model : ConcreteCpu) (s : Joined α) (f : IA64Tcg.Facts) (c : Context)
    (low high address : Word) (index : BitVec 2)
    (facts : ∀ packet, sdmM50Packet low high address index = some packet →
      IA64Tcg.Sound s.data packet.slot f ∧ EntryFacts s packet.slot {c with stopAfter := packet.stopAfter}) :
    cM50Boundary s f c low high address index = sdmM50Boundary model s c low high address index := by
  unfold cM50Boundary sdmM50Boundary
  rw [m50Packet_matches]
  cases decoded : sdmM50Packet low high address index with
  | none => rfl
  | some packet =>
    obtain ⟨sound, entry⟩ := facts packet decoded
    have body : cM50Data s.data packet.slot f = sdmM50Data model s.data packet.slot := by
      unfold cM50Data sdmM50Data
      rw [IA64Tcg.sourcePredicate_eq _ _ _ sound]
    change some (IA64Add.emittedSlot s packet.slot (cM50Data s.data packet.slot f)
      {c with stopAfter := packet.stopAfter}) = some (IA64Add.referenceSlot s packet.slot
        (sdmM50Data model s.data packet.slot) {c with stopAfter := packet.stopAfter})
    rw [body, IA64Add.emittedSlot_eq _ _ _ _ entry]

inductive M43Core where
  | rr | dbr | ibr | pkr | pmc | pmd | cpuid
  deriving DecidableEq

-- SDM Update §4.4.7.10. RR uses the system source operand view.
-- The other core forms use the indexed-register operand view.
def M43Core.ext : M43Core → BitVec 6
  | .rr => 0x10
  | .dbr => 0x11
  | .ibr => 0x12
  | .pkr => 0x13
  | .pmc => 0x14
  | .pmd => 0x15
  | .cpuid => 0x17

def M43Core.form (reg : M43Core) : Form :=
  .mSystem 1 reg.ext (if reg = .rr then .fromRegion else .fromIndexed)

def cM43Core : M43Core → FormDecoder
  | .rr => bundleMOV_RRGR
  | .dbr => bundleMOV_DBRGR_INDEXED
  | .ibr => bundleMOV_IBRGR_INDEXED
  | .pkr => bundleMOV_PKRGR_INDEXED
  | .pmc => bundleMOV_PMCGR_INDEXED
  | .pmd => bundleMOV_PMDGR_INDEXED
  | .cpuid => bundleMOV_CPUID_INDEXED

def sdmM43Row (reg : M43Core) : InstructionRow := fun unit raw address slot =>
  if unit = mUnit ∧ raw.extractLsb' 37 4 = 1 ∧ raw.extractLsb' 33 3 = 0 ∧
      raw.extractLsb' 27 6 = reg.ext then
    let idx := (raw.extractLsb' 20 7).zeroExtend 8
    sdmRowRecord unit raw address slot ((raw.extractLsb' 0 6).zeroExtend 8)
      ((raw.extractLsb' 6 7).zeroExtend 8)
      (if reg = .rr then idx else 0) (if reg = .rr then 0 else idx) 0 0 2
  else 0

def sdmM43Core (reg : M43Core) := sdmOrdinaryBundle (sdmM43Row reg)

theorem m43Core_matches (reg : M43Core) (low high address : Word) (index : BitVec 2) :
    cM43Core reg low high address index = sdmM43Core reg low high address index := by
  have complete : BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit reg.form (cM43Core reg) := by
    cases reg
    · exact MOV_RRGR_complete
    · exact MOV_DBRGR_INDEXED_complete
    · exact MOV_IBRGR_INDEXED_complete
    · exact MOV_PKRGR_INDEXED_complete
    · exact MOV_PMCGR_INDEXED_complete
    · exact MOV_PMDGR_INDEXED_complete
    · exact MOV_CPUID_INDEXED_complete
  have row (unit : UnitCode) (raw : Slot) (address : Word) (slot : BitVec 8) :
      aOpcode mUnit iUnit bUnit fUnit reg.form unit raw address slot =
        sdmM43Row reg unit raw address slot := by
    cases reg <;>
      dsimp only [M43Core.form, M43Core.ext, sdmM43Row, aOpcode, formUnit, aEncoding,
        aRecord, aRecordTail, aQualifier, aR1, aR2, aR3, aImm, aPred, aBranchRegister,
        aStatusField, aFpPrecision, aPredUpdate, updateByRegister, updateByImmediate,
        memAcquire, memRelease, aUnc, aClearP2, aCheckFp, fpLoadAttributes,
        memorySystemEncoding, reg, sdmRowRecord] <;> bv_decide
  exact sdmRowOfBundle reg.form (cM43Core reg) (fun _ => true)
    (sdmM43Row reg) complete (by simpa using row) _ _ _ _

def cM43DahrPacket := cDahrPacket cM43ConditionalIllegal
def sdmM43DahrPacket := sdmDahrPacket publishedM43Dahr (fun raw => raw.extractLsb' 0 6)

def cM43DahrData (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (f : IA64Tcg.Facts) :
    IA64Tcg.Outcome α :=
  if IA64Tcg.sourcePredicate s i f then .fault .illegal i.ip i.ri i.raw s else .nullified s

-- Update pp.163–164 checks for missing DAHR before target, NaT or index
-- checks. Its old-model outcome is an Illegal Operation request.
def sdmM43DahrData (_model : ConcreteCpu) (s : IA64Tcg.State α) (i : IA64Tcg.Slot) :
    IA64Tcg.Outcome α :=
  if IA64Tcg.SDM.qualified s i.qp then .fault .illegal i.ip i.ri i.raw s else .nullified s

def cM43DahrBoundary (s : Joined α) (f : IA64Tcg.Facts) (c : Context)
    (low high address : Word) (index : BitVec 2) : Option (Boundary α) :=
  (cM43DahrPacket low high address index).map fun packet =>
    IA64Add.emittedSlot s packet.slot (cM43DahrData s.data packet.slot f)
      {c with stopAfter := packet.stopAfter}

def sdmM43DahrBoundary (model : ConcreteCpu) (s : Joined α) (c : Context)
    (low high address : Word) (index : BitVec 2) : Option (Boundary α) :=
  (sdmM43DahrPacket low high address index).map fun packet =>
    IA64Add.referenceSlot s packet.slot (sdmM43DahrData model s.data packet.slot)
      {c with stopAfter := packet.stopAfter}

theorem m43DahrBoundary_matches (model : ConcreteCpu) (s : Joined α) (f : IA64Tcg.Facts) (c : Context)
    (low high address : Word) (index : BitVec 2)
    (facts : ∀ packet, sdmM43DahrPacket low high address index = some packet →
      IA64Tcg.Sound s.data packet.slot f ∧ EntryFacts s packet.slot {c with stopAfter := packet.stopAfter}) :
    cM43DahrBoundary s f c low high address index = sdmM43DahrBoundary model s c low high address index := by
  have decode : cM43DahrPacket low high address index = sdmM43DahrPacket low high address index :=
    dahrPacket_matches _ _ _ _ _ _ m43DahrMatchesOldModelConditionalFaultPath
  unfold cM43DahrBoundary sdmM43DahrBoundary
  rw [decode]
  cases decoded : sdmM43DahrPacket low high address index with
  | none => rfl
  | some packet =>
    obtain ⟨sound, entry⟩ := facts packet decoded
    have body : cM43DahrData s.data packet.slot f = sdmM43DahrData model s.data packet.slot := by
      unfold cM43DahrData sdmM43DahrData
      rw [IA64Tcg.sourcePredicate_eq _ _ _ sound]
    change some (IA64Add.emittedSlot s packet.slot (cM43DahrData s.data packet.slot f)
      {c with stopAfter := packet.stopAfter}) = some (IA64Add.referenceSlot s packet.slot
        (sdmM43DahrData model s.data packet.slot) {c with stopAfter := packet.stopAfter})
    rw [body, IA64Add.emittedSlot_eq _ _ _ _ entry]

theorem m43_form :
    (∀ reg low high address index,
      cM43Core reg low high address index = sdmM43Core reg low high address index) ∧
    (∀ {α : Type} (model : ConcreteCpu) (s : Joined α) (f : IA64Tcg.Facts) (c : Context)
        (low high address : Word) (index : BitVec 2),
      (∀ packet, sdmM43DahrPacket low high address index = some packet →
        IA64Tcg.Sound s.data packet.slot f ∧
          EntryFacts s packet.slot {c with stopAfter := packet.stopAfter}) →
      cM43DahrBoundary s f c low high address index = sdmM43DahrBoundary model s c low high address index) :=
  ⟨m43Core_matches, @m43DahrBoundary_matches⟩
