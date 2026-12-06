/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FullDecodeImplementation
open FullDecodeSpec

abbrev FormDecoder := Word → Word → Word → BitVec 2 → Observation
abbrev InstructionRow := UnitCode → Slot → Word → BitVec 8 → Observation

def sdmOrdinaryBundle (row : InstructionRow) : FormDecoder :=
  fun low high address index =>
    let code := templateBits low
    if validTemplate code = true ∧ index < 3 then
      row (templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit code index)
        (slotBits low high index) address (index.zeroExtend 8)
    else 0

def sdmRowView (decode : FormDecoder) (keep : Observation → Bool) : FormDecoder :=
  fun low high address index =>
    let decoded := decode low high address index
    if keep decoded then decoded else 0

def sdmRowRecord (unit : UnitCode) (raw : Slot) (address : Word) (slot qp r1 r2 r3 : BitVec 8)
    (metadata : BitVec 48) (imm : Word) (tail : BitVec 82) : Observation :=
  1#1 ++ unit.zeroExtend 32 ++ raw.zeroExtend 64 ++ address ++ slot ++
    qp ++ r1 ++ r2 ++ r3 ++ metadata ++ imm ++ tail

theorem sdmKeepPresence (keep : Observation → Bool) (decoded : Observation) (blocked : Bool) :
    (keep decoded && (decoded.getLsbD 394 && blocked)) =
      ((if keep decoded then decoded else 0).getLsbD 394 && blocked) := by
  cases decision : keep decoded <;> simp [decision]

theorem sdmRowOfBundle (form : Form) (decode : FormDecoder)
    (keep : Observation → Bool) (row : InstructionRow)
    (complete : BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit form decode)
    (row_matches : ∀ unit raw address slot,
      (let decoded := aOpcode mUnit iUnit bUnit fUnit form unit raw address slot
       if keep decoded then decoded else 0) = row unit raw address slot)
    (low high address : Word) (index : BitVec 2) :
    sdmRowView decode keep low high address index = sdmOrdinaryBundle row low high address index := by
  unfold sdmRowView sdmOrdinaryBundle
  rw [(complete low high address index).1]
  simp only [aBundle]
  split
  · apply row_matches
  · split <;> rfl

end FullDecodeImplementation
