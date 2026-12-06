/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

theorem dirtyOps_match (reg : IA64Tcg.Reg) (known : Option (Nat → BitVec 64)) :
    cDirtyOps reg known = dirtyOpsSpec reg known := by
  by_cases staticReg : reg.val < 32
  · simp [cDirtyOps, dirtyOpsSpec, staticReg, show ¬ 32 ≤ reg.val by omega]
  · cases known <;> simp [cDirtyOps, dirtyOpsSpec, staticReg, show 32 ≤ reg.val by omega]

end IA64Alu

namespace IA64Alu

theorem ordinaryNatKind_match (tag : Opcode) : cOrdinaryNatKind tag = ordinaryNatSpec tag := by
  cases tag <;> rfl

end IA64Alu
