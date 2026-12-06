/- SPDX-License-Identifier: GPL-2.0-or-later -/

private theorem fillRead_matches (i : FillInput) (addr : Word) :
    fillReadC i addr = spillRamWord (i.ram addr) (i.rsc.getLsbD 4) := by
  have endian : decide (i.rsc &&& 16 ≠ 0) = i.rsc.getLsbD 4 := by bv_decide
  simp only [fillReadC, endian]

private theorem fillAddress_matches (s : FillState) (dirty : s.dirty = -1)
    (dirtyNat : s.dirtyNat = 0) : fillAddressC s = fillAddress s := by
  unfold fillAddressC fillAddress
  rw [dirty, dirtyNat]
  have offset : (s.clean + s.cleanNat + (-1) + 0 + 1) * 8 =
      8 * (s.clean + s.cleanNat) := by omega
  dsimp only
  rw [offset]

private theorem fillPhysical_matches (s : FillState) (dirty : s.dirty = -1) :
    fillPhysicalC s = fillPhysical s := by
  simp only [fillPhysicalC, fillPhysical, dirty, wrapPhys_matches]
  have bound : s.clean + (-1) + 1 = s.clean := by omega
  rw [bound]

private theorem fillPhysical_in_file (s : FillState) : fillPhysical s < 96 := by
  let k := (s.bol.toNat : Int) - s.clean
  have bounds : 0 ≤ k % 96 ∧ k % 96 < 96 :=
    ⟨Int.emod_nonneg _ (by decide), Int.emod_lt_of_pos _ (by decide)⟩
  change (BitVec.ofInt 32 (k % 96)) < 96
  rw [BitVec.lt_def, BitVec.toNat_ofInt]
  have k32 : k % 96 % (2^32 : Int) = k % 96 :=
    Int.emod_eq_of_lt bounds.1 (by omega)
  change (k % 96 % (2^32 : Int)).toNat < 96
  rw [k32]
  omega

private theorem fillCollection_matches (i : FillInput) (s : FillState) (addr : Word)
    (saved : s.load = some (collectWord addr, backingCollection i (collectWord addr))) :
    fillCollectionC i s addr = backingCollection i (collectWord addr) := by
  simp only [fillCollectionC, collectWord_matches, saved, if_pos rfl, fullRnatMaskC,
    backingCollection]
  congr 1 <;> bv_decide

theorem fillFromBackingStore_matches (i : FillInput) (s : FillState)
    (ready : fillReady i s) : fillUpdateC i s = fillFromBackingStore i s := by
  obtain ⟨dirty, dirtyNat, _, _, _, _, _, _, base, rename, _, _, saved, _⟩ := ready
  have maps := physToVirt_matches s.sof s.sor s.rrb s.bol (fillPhysical s) base
    (fillPhysical_in_file s) rename
  simp only [fillUpdateC, fillFromBackingStore, fillAddress_matches s dirty dirtyNat,
    fillPhysical_matches s dirty, maps, fillCollection_matches i s _ saved, fillRead_matches,
    dirty, Int.add_sub_cancel, collectBit_matches, collectWord_matches]
  let p := fillPhysical s
  let v := physToVirt s.sof s.sor s.rrb s.bol p
  have guard : (v < s.sof.zeroExtend 32 ∧ 32 + v ≠ 0) ↔ v < s.sof.zeroExtend 32 := by
    generalize s.sof = sof
    bv_decide
  have index : 32 + v - 32 = v := by bv_decide
  have tag (val : Word) : (val &&& 1 != 0) = val.getLsbD 0 := by bv_decide
  dsimp only [v, p] at guard index
  simp only [show (-1 : Int) + 1 = 0 by decide, guard, index, tag, fillStore,
    if_pos rfl, if_true]

theorem completeFinalPayload_matches (i : FillInput) (s : FillState)
    (ready : fillReady i s) :
    completeFinalPayloadC i s = some (fillFromBackingStore i s) := by
  have dirty := ready.1
  have dirtyNat := ready.2.1
  have update := fillFromBackingStore_matches i s ready
  obtain ⟨_, _, _, _, _, _, _, _, _, _, _, payload, _⟩ := ready
  rw [completeFinalPayloadC, fillAddress_matches s dirty dirtyNat, collectBit_matches]
  simp only [dirty, dirtyNat, payload]
  have enter : ¬ (0 ≤ (-1 : Int) ∧ 0 ≤ (0 : Int)) := by decide
  have exit : ¬ ((-1 : Int) + 1 < 0 ∨ (0 : Int) < 0) := by decide
  simp only [if_neg enter, if_neg exit, if_false, update]

private theorem crossingAddresses (bsp : Word) (aligned : bsp.extractLsb' 0 3 = 0)
    (index : collectBit bsp = 62) :
    collectWord bsp = bsp + 8 ∧ collectWord (bsp + 8) = bsp + 8 ∧
      collectBit (bsp + 8) = 63 := by
  simp only [collectBit, collectWord] at *
  bv_decide

theorem completeCollectionAndPayload_matches (i : FillInput) (s : FillState)
    (ready : fillCrossingReady i s) :
    completeCollectionAndPayloadC i s = some (fillAcrossCollection i s) := by
  obtain ⟨dirty, dirtyNat, clean, cleanNat, positive, invalid, base, rename, aligned,
    phase, store, _, spill, payloadRam, collectionRam, uninterrupted, shadow⟩ := ready
  obtain ⟨collection, collectNext, phaseNext⟩ := crossingAddresses s.bsp aligned phase
  have addr : fillAddressC s = s.bsp + 8 := by
    simp only [fillAddressC, clean, cleanNat, dirty, dirtyNat]
    generalize s.bsp = bsp
    bv_decide
  have storeNext : s.bsp + 16 - 8 = s.bsp + 8 := by
    generalize s.bsp = bsp
    bv_decide
  have finalStore : s.bsp + 8 - 8 = s.bsp := by
    generalize s.bsp = bsp
    bv_decide
  have image (val : Word) :
      val &&& fullRnatMaskC = (val.extractLsb' 0 63).zeroExtend 64 := by
    unfold fullRnatMaskC
    bv_decide
  have first : fillLoadCollectionC i s = fillCollectionFirst i s := by
    simp only [fillLoadCollectionC, fillCollectionFirst, addr, collectWord_matches,
      collectNext, fillRead_matches, store, storeNext, dirtyNat, Int.add_sub_cancel, image,
      show (-1 : Int) + 1 = 0 by decide, backingCollection]
    rfl
  have subZero (value : Word) : value - (0 : Word) = value := by bv_decide
  have final : fillReady i (fillCollectionFirst i s) := by
    dsimp only [fillReady, fillCollectionFirst, fillAddress]
    simp only [clean, cleanNat, Int.add_zero, Int.mul_zero, show BitVec.ofInt 64 0 = 0 by decide,
      subZero, finalStore, collection]
    exact ⟨dirty, trivial, by decide, by decide, by decide, by decide, positive, invalid, base, rename,
      aligned, by rw [phase]; decide, trivial, by rwa [← collection], by rwa [← collection],
      payloadRam, collectionRam, uninterrupted, shadow⟩
  simpa only [completeCollectionAndPayloadC, addr, collectBit_matches, phaseNext, if_pos rfl,
    first, fillAcrossCollection] using completeFinalPayload_matches i (fillCollectionFirst i s) final

private def crossingFillStart : FillState :=
  { sof := 1, sor := 0, rrb := 0, bol := 95
    bsp := 0x1f0, bspstore := 0x200, dirty := -1, dirtyNat := -1
    clean := 0, cleanNat := 0, invalid := 96, cfle := true
    physical := fun _ => (0, false), stacked := fun _ => (0, false)
    spillAddress := 0x3f8, spill := ⟨0, 0⟩, load := none }

private def crossingFillInput (be : Bool) : FillInput :=
  { rsc := if be then 16 else 0
    ram := fun addr =>
      if addr = 0x1f0 then 0x8877665544332211
      else if be then 0x0000000000000040 else 0x4000000000000000
    stableRead := fun _ => True, uninterrupted := True, noShadow := True }

example (be : Bool) :
    fillCrossingReady (crossingFillInput be) crossingFillStart := by
  cases be <;>
    simp only [fillCrossingReady, crossingFillStart, crossingFillInput, true_and, and_true] <;>
    decide

example (be : Bool) :
    (completeCollectionAndPayloadC (crossingFillInput be) crossingFillStart).map
      (fun next => (next.bsp, next.bspstore, next.dirty, next.dirtyNat, next.invalid,
        next.cfle, next.physical 95, next.stacked 0, next.stacked 1)) =
    some (0x1f0, 0x1f0, 0, 0, 95, false,
      ((if be then 0x1122334455667788 else 0x8877665544332211), true),
      ((if be then 0x1122334455667788 else 0x8877665544332211), true),
      (0, false)) := by
  cases be <;> rfl
