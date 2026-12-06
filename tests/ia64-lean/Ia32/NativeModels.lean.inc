/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

theorem branchIaGate_matches (psr : BitVec 64) (native : Bool) :
    (cNative_jump psr (if native then 1 else 0)).getLsbD 0 = (psr.getLsbD 22 || !native) := by
  dsimp only [cNative_jump]
  bv_decide

theorem rfiIaGate_matches (psr : BitVec 64) (native : Bool) :
    (cNative_rfi psr (if native then 1 else 0)).getLsbD 0 = (psr.getLsbD 34 && !native) := by
  dsimp only [cNative_rfi]
  bv_decide

-- Hardware IA-32 application mode predates the dual-core generation.
-- Montecito reference manual §2.8 and 9300 reference manual §2.7 describe
-- PAL pre-boot and OS translation support for the subsequent processors.
def nativeModelNames : List String :=
  ["deerfield", "deerfield-1000", "itanium", "madison", "madison-1400-1.5m", "madison-1400-4m",
   "madison-1500", "madison-1600-3m", "madison-1600-9m", "mckinley", "mckinley-1000",
   "mckinley-900", "merced", "merced-800"]

theorem nativeModelTable_matches :
    nativeModelTable.length = 38 ∧
      (nativeModelTable.filterMap fun row => if row.2 then some row.1 else none) = nativeModelNames := by
  decide

#print axioms branchIaGate_matches
#print axioms rfiIaGate_matches
#print axioms nativeModelTable_matches

end IA64.IA32Logic
