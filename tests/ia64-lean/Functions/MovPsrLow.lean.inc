/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace MovPsrLow

open FullDecodeSpec FullDecodeImplementation

def encoding (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (StatusRegisterWriteEmission.format .mov) low high index

theorem helperSelector (low high ip : Word) (index : BitVec 2) (admitted : encoding low high index) :
    ((StatusRegisterWriteEmission.decoded (bundleMOV_GRPSR low high ip index)).imm != 0) = true := by
  obtain ⟨wire, _⟩ := StatusRegisterWriteEmission.decodeContract .mov low high ip index
  rw [← show StatusRegisterWriteEmission.decode .mov low high ip index =
      bundleMOV_GRPSR low high ip index from rfl, wire]
  obtain ⟨valid, bounded, unit, bits⟩ := admitted
  simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
    StatusRegisterWriteEmission.recordPublication]
  rfl

def cUpdate (old value : Word) (low : Bool) : Word :=
  if low then (old &&& 0xffffffff00000000#64) ||| (value &&& 0xffffffff#64) else value

theorem writeLow (old value : Word) :
    cUpdate old value true = old.extractLsb' 32 32 ++ value.extractLsb' 0 32 := by
  unfold cUpdate
  bv_decide

theorem lowHelperAtBundle (low high ip old value : Word) (index : BitVec 2)
    (admitted : encoding low high index) (inflight deferred : Bool) :
    let selected := StatusRegisterWriteEmission.decoded (bundleMOV_GRPSR low high ip index)
    let next := cUpdate old value (selected.imm != 0)
    let changed := next != old
    let state := if changed then SystemMaskFamily.install old next inflight deferred
      else { psr := old, icInflight := inflight, interruptDeferred := deferred,
             flushProtectionKeys := false, swapBank := false }
    state.psr = old.extractLsb' 32 32 ++ value.extractLsb' 0 32 ∧
    state.swapBank = false ∧
    (changed = true ↔ value.extractLsb' 0 32 ≠ old.extractLsb' 0 32) := by
  dsimp only
  rw [helperSelector _ _ _ _ admitted, writeLow]
  generalize h : old.extractLsb' 32 32 ++ value.extractLsb' 0 32 = next
  have unchanged : next = old ↔ value.extractLsb' 0 32 = old.extractLsb' 0 32 := by
    rw [← h]
    bv_decide
  have bn : old[44] = next[44] := by
    rw [← h]
    bv_decide
  by_cases eq : next = old
  · have same := unchanged.mp eq
    simp [eq, same]
  · have diff : value.extractLsb' 0 32 ≠ old.extractLsb' 0 32 := fun hit => eq (unchanged.mpr hit)
    simp [eq, diff, SystemMaskFamily.install, bn]

end MovPsrLow
