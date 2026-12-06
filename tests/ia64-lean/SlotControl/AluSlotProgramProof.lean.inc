/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open IA64Slot FullDecodeImplementation FullDecodeSpec

private theorem useFast_match (d : IA64Tcg.Slot) (o : AluSlotOptions)
    (flags : d.malformed = false ∧ d.illegalPlacement = false ∧
      d.reservedField = false ∧ d.missingFeature = false) :
    fastGuard d o.facts ↔ useFast d o := by
  have nonzero : d.dst ≠ 0 ↔ 0 < d.dst.val := by
    constructor
    · intro h
      have v : d.dst.val ≠ 0 := fun zero => h (Fin.ext zero)
      omega
    · intro positive eq
      rw [eq] at positive
      exact (Nat.lt_irrefl 0) positive
  simp [fastGuard, IA64Add.fastGuard, useFast, flags.1, flags.2.1, flags.2.2.1, flags.2.2.2,
    nonzero, Nat.max_lt, and_assoc, and_left_comm, and_comm]

private theorem issue_match (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (body : List IrValueInsn) (fast : Option (List IrValueInsn))
    (flags : d.malformed = false ∧ d.illegalPlacement = false ∧
      d.reservedField = false ∧ d.missingFeature = false) :
    cIssue o d body fast = issueSpec o d body fast := by
  have ordinary : cNormalIssue o d body = normalIssueSpec o d body := by
    simp only [cNormalIssue, normalIssueSpec, frameOps_match, predicateGate_match]
    split <;> rfl
  cases fast <;> simp [cIssue, issueSpec, ordinary, useFast_match d o flags]

private theorem successSlot_match (ip : IA64Slot.Word) (slot : IA64Slot.Slot) :
    cSuccessSlot slot = (SDM.successor ip slot false).slot.setWidth 32 := by
  cases slot <;> rfl

private theorem slotProgram_match (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (body : List IrValueInsn) (fast : Option (List IrValueInsn))
    (flags : d.malformed = false ∧ d.illegalPlacement = false ∧
      d.reservedField = false ∧ d.missingFeature = false) :
    cSlotProgram s o d body fast = slotSpec s o d body fast := by
  simp only [cSlotProgram, slotSpec, issue_match _ _ _ _ flags, riShape_matches, debugOps_match,
    successShape_matches, trapShape_matches, advanceShape_matches, successSlot_match d.ip]
  rfl

def cBundleSlotProgram (s : State) (o : AluSlotOptions) (tag : Opcode)
    (low high ip : BitVec 64) (index : BitVec 2) : Option (List AluSlotOp) := do
  let body ← cBundleOrdinaryBody o.valueCaps tag low high ip index o.masksClear o.masksSet o.masksDirty
  let decoded := emittedRecord (decode tag low high ip index)
  let fast := cBundleFastBody o.valueCaps tag low high ip index o.masksClear o.masksSet o.readOrder
  return cSlotProgram s o decoded body fast

theorem bundleSlotProgram_match (s : State) (o : AluSlotOptions) (tag : Opcode)
    (low high ip : BitVec 64) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format tag) low high index) :
    cBundleSlotProgram s o tag low high ip index =
      some (bundleSlotProgramSpec s o tag (sdmRecord tag (slotBits low high index) ip index)) := by
  have present := (decodeComplete tag low high ip index).2.mpr encoding
  have flags : let d := sdmRecord tag (slotBits low high index) ip index
      d.malformed = false ∧ d.illegalPlacement = false ∧ d.reservedField = false ∧
        d.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
  simp only [cBundleSlotProgram, bundleOrdinaryBody_match _ _ _ _ _ _ _ _ _ encoding,
    bundleFastBody_match _ _ _ _ _ _ _ _ _ encoding, decodedRecord_eq _ _ _ _ _ present]
  exact congrArg some (slotProgram_match _ _ _ _ _ flags)

def valueAndFrameEmission := And.intro valueAndFrameComponents bundleSlotProgram_match

end IA64Alu
