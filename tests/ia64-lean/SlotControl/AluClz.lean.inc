/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

def leadingZeroFormat : Form := .iMajorSeven .i9 1 1 1 (some 3)

def leadingZeroFields (raw : Slot) (address : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  emittedRecord (aRecord leadingZeroFormat iUnit raw address (index.zeroExtend 8))

def leadingZeroHelper : IA64HelperEmitters.Declaration := ⟨"clz_i64", .i64, [.i64, .i64], 5⟩

def leadingZeroValueSpec (cap : Bool) (dst src : ValueArgument) : List IrValueInsn :=
  [⟨if cap then .clz else .clzCall, [dst, src, .constant 64]⟩]

end IA64Alu
