
/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64Mmu

theorem presentTrAttribute (a : BitVec 3) :
    cAttributeInsertable a = virtualDataAttributeDefined a := by decide +revert

theorem presentVhptAttribute (a : BitVec 3) :
    cAttributeVhpt a = virtualDataAttributeDefined a := by decide +revert

theorem virtualControlSpeculation (a : BitVec 3) (h : virtualDataAttributeDefined a) :
    cAttributeSpeculates a = permitsControlSpeculation a := by decide +revert

theorem dataLoadFenceSelection (a : BitVec 3) (access : AttributeAccess) :
    cAttributeStoreLoadFence a access = localStoreLoadFence a access := by
  cases access <;> decide +revert

theorem translatedSemaphoreAttribute (a : BitVec 3) :
    cAttributeAllowsSemaphore a = supportsBaselineSemaphore a := by decide +revert

theorem physicalDataSelection (a : BitVec 64) :
    cPhysicalDataAttribute a = physicalDataAttribute a := by
  unfold cPhysicalDataAttribute physicalDataAttribute
  have h : a.getLsbD 63 = !(a < 0x8000000000000000#64) := by bv_decide
  rw [h]
  by_cases lt : a < 0x8000000000000000#64
  · rw [if_pos lt]
    simp [lt]
  · rw [if_neg lt]
    simp [lt]

end IA64Mmu
