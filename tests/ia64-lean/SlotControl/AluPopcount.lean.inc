/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

def populationFormat : Form := .iMajorSeven .i9 1 1 1 (some 2)

def populationFields (raw : Slot) (address : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  emittedRecord (aRecord populationFormat iUnit raw address (index.zeroExtend 8))

-- The generic call uses the same output and input handles as INDEX_op_ctpop.
-- Its metadata is independent of the operand identities.
def populationHelper : IA64HelperEmitters.Declaration := ⟨"ctpop_i64", .i64, [.i64], 5⟩

def populationValueSpec (cap : Bool) (dst src : ValueArgument) : List IrValueInsn :=
  [⟨if cap then .ctpop else .ctpopCall, [dst, src]⟩]

end IA64Alu
