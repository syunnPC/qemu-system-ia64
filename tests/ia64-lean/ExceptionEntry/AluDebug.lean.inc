/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Add FullDecodeSpec FullDecodeImplementation

def observeInstructionDebug (cfg : Before) (breakpoints : Breakpoints) (boundary : Boundary α) :
    Option (IA64Tcg.State α × (Observation × Option Word)) :=
  match boundary with
  | .debug issued address =>
    let before := beforeFromBoundary cfg issued
    let fault : Fault := ⟨address.bundle, address.slot.setWidth 32, 0⟩
    if cNativeOrdinary before then
      (cInstructionDebug before fault breakpoints).map fun observed => (issued.data, observed)
    else none
  | _ => none

theorem a1a5DebugRequested (tag : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s : Joined α) (facts : IA64Tcg.Facts) (ctx : Context)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index)
    (sound : IA64Tcg.Sound s.data (IA64Alu.sdmRecord tag (slotBits low high index) ip index) facts)
    (entry : EntryFacts s (IA64Alu.sdmRecord tag (slotBits low high index) ip index)
      {ctx with stopAfter := templateAddStop (templateBits low) index}) :
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let slot := realSlot i.ri
    let ctrl := setEntry s.control slot
    IA64Slot.SDM.instructionDebug ctrl.psr = true →
    IA64Alu.sourceBundleStep tag low high ip index s facts ctx =
      .debug { s with control := ctrl } ⟨ip, slot.number⟩ := by
  intro i slot ctrl enabled
  obtain ⟨_, operands, _, related⟩ :=
    IA64Alu.sdmBundleRefines tag low high ip index s facts ctx encoding sound entry
  rw [related]
  simp only [IA64Alu.sdmBundleStep, IA64Add.referenceSlot]
  change (if IA64Slot.SDM.instructionDebug ctrl.psr then
    Boundary.debug { s with control := ctrl } ⟨i.ip, slot.number⟩ else _) = _
  rw [if_pos enabled] <;> rfl

theorem a1a5InstructionDebugEntry (tag : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (s : Joined α) (facts : IA64Tcg.Facts) (ctx : Context)
    (cfg : Before) (breakpoints : Breakpoints)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index)
    (sound : IA64Tcg.Sound s.data (IA64Alu.sdmRecord tag (slotBits low high index) ip index) facts)
    (entry : EntryFacts s (IA64Alu.sdmRecord tag (slotBits low high index) ip index)
      {ctx with stopAfter := templateAddStop (templateBits low) index})
    (aligned : ip &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0) :
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    let slot := realSlot i.ri
    let atEntry := { s with control := setEntry s.control slot }
    let before := beforeFromBoundary cfg atEntry
    let fault : Fault := ⟨ip, slot.number.setWidth 32, 0⟩
    nativeOrdinary before →
    SDM.instructionDebugGate ip before.psr breakpoints = true →
    IA64Alu.sourceBundleStep tag low high ip index s facts ctx =
      .debug atEntry ⟨ip, slot.number⟩ ∧
    observeInstructionDebug cfg breakpoints
      (IA64Alu.sourceBundleStep tag low high ip index s facts ctx) =
      some (s.data, SDM.instructionDebugEntry before fault) := by
  intro i slot atEntry before fault native active
  have triggered := active
  simp only [SDM.instructionDebugGate, Bool.and_eq_true] at triggered
  have enabled : IA64Slot.SDM.instructionDebug atEntry.control.psr = true := by
    have bit : atEntry.control.psr.getLsbD 24 = true := triggered.1.1
    unfold IA64Slot.SDM.instructionDebug
    generalize atEntry.control.psr = psr at bit ⊢
    bv_decide
  have issued : IA64Alu.sourceBundleStep tag low high ip index s facts ctx =
      .debug atEntry ⟨ip, slot.number⟩ :=
    a1a5DebugRequested tag low high ip index s facts ctx encoding sound entry enabled
  have valid : slot.number.setWidth 32 < 3 := by cases slot <;> decide
  refine ⟨issued, ?_⟩
  rw [issued]
  unfold observeInstructionDebug
  change (if cNativeOrdinary before then (cInstructionDebug before fault breakpoints).map _
    else none) = _
  rw [if_pos ((nativeOrdinary_matches before).mpr native)]
  change (cInstructionDebug before fault breakpoints).map _ = _
  rw [instructionDebugMatches before fault breakpoints aligned ivaAligned valid]
  have hit : SDM.instructionDebugGate fault.bundle before.psr breakpoints = true := active
  rw [if_pos hit]
  rfl

end IA64ExceptionEntry
