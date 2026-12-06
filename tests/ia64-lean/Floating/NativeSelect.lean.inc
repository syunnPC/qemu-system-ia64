/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FpNativeSelect
open IA64.Floating FullDecodeImplementation FullDecodeSpec

-- SDM Vol. 3 p. 3:134 and §4.6.2.
def select (mask left right : Register) : Register :=
  if (mask = natVal ∨ left = natVal) ∨ right = natVal then natVal
  else integerRegister ((significand left &&& significand mask) |||
    (significand right &&& ~~~(significand mask)))

theorem resultMatches (mask left right : Source) (hm : canonicalSource mask)
    (hl : canonicalSource left) (hr : canonicalSource right) :
    cSelect mask left right = select (sourceValue mask) (sourceValue left) (sourceValue right) := by
  unfold cSelect select
  simp only [cIsNaT_matches _ hm, cIsNaT_matches _ hl, cIsNaT_matches _ hr,
    cHelperSig_matches, cInteger_matches]
  split
  · rw [cSpillResult_matches, cNaT_matches, spillBits, fillSpill]
  · rfl

def encoding (low high : FullDecodeSpec.Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit .f3 low high index

def writeFromWire (wire : Observation) (read : BitVec 7 → Source) (s : FpWriteState) :
    FpWriteState :=
  let dest := wire.extractLsb' 210 7
  let mask := wire.extractLsb' 202 7
  let left := wire.extractLsb' 194 7
  let right := wire.extractLsb' 186 7
  cProjectedWrite s dest (cSelect (read mask) (read left) (read right)) false 0 false

private theorem fields (unit : UnitCode) (raw : Slot) (ip : FullDecodeSpec.Word) (index : BitVec 2) :
    let wire := aRecord .f3 unit raw ip (index.zeroExtend 8)
    wire.extractLsb' 210 7 = raw.extractLsb' 6 7 ∧
    wire.extractLsb' 202 7 = raw.extractLsb' 13 7 ∧
    wire.extractLsb' 194 7 = raw.extractLsb' 20 7 ∧
    wire.extractLsb' 186 7 = raw.extractLsb' 27 7 := by
  dsimp only [aRecord, aR1, aR2, aR3, aQualifier, aRecordTail, aPred, if_true, reg]
  bv_decide

def Writeback : Prop :=
  ∀ (low high ip : FullDecodeSpec.Word) (index : BitVec 2)
    (read : BitVec 7 → Source) (s : FpWriteState),
    encoding low high index →
    let raw := slotBits low high index
    let dest := raw.extractLsb' 6 7
    let mask := raw.extractLsb' 13 7
    let left := raw.extractLsb' 20 7
    let right := raw.extractLsb' 27 7
    1 < dest →
    (∀ reg, reg = mask ∨ reg = left ∨ reg = right →
      canonicalSource (read reg) ∧ sourceValue (read reg) = s.fr reg) →
    writeFromWire (bundleFSELECT low high ip index) read s =
      ⟨fun reg => if reg = dest then select (s.fr mask) (s.fr left) (s.fr right) else s.fr reg,
        markFpModified dest s.psr, s.live || decide (32 ≤ dest)⟩

theorem writeback : Writeback := by
  intro low high ip index read s encoded raw dest mask left right writable sources
  obtain ⟨valid, bounded, unit, bits⟩ := encoded
  obtain ⟨hm, em⟩ := sources mask (Or.inl rfl)
  obtain ⟨hl, el⟩ := sources left (Or.inr (Or.inl rfl))
  obtain ⟨hr, er⟩ := sources right (Or.inr (Or.inr rfl))
  rw [(FSELECT_complete low high ip index).1]
  simp only [aBundle, aOpcode, if_pos (And.intro valid bounded), if_pos (And.intro unit bits)]
  let template := templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index
  have ⟨d, m, l, r⟩ := fields template raw ip index
  change writeFromWire (aRecord .f3 template raw ip (index.zeroExtend 8)) read s = _
  unfold writeFromWire
  dsimp only
  rw [d, m, l, r, resultMatches _ _ _ hm hl hr, em, el, er]
  have validDest : ¬ (raw.extractLsb' 6 7) ≤ 1 := BitVec.not_le.mpr writable
  simp only [cProjectedWrite, if_neg validDest, Bool.false_eq_true, if_false, helperMark_matches] <;> rfl

end IA64FpNativeSelect
