/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

theorem irValue_match (caps : ValueCapabilities) (call : ValueOp × List ValueArgument) :
    cIrValue caps call = irValueSpec caps call := by
  fun_cases cIrValue caps call <;> simp [cIrValue, irValueSpec, emit, one, genMove, moveSpec,
    gen_add, gen_sub, gen_and, gen_or, gen_xor, gen_shl, gen_shr, genAddi, genXori, extractLow,
    zeroFold, constantBinary, andImmediate]
  case case20 => split <;> simp_all
  all_goals (try simp_all) <;> rfl

end IA64Alu
