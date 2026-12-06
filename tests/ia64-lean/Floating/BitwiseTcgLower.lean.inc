/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpBitwise

open IA64Alu (ValueArgument IrValueOpcode IrValueInsn ValueOp ValueCapabilities)

structure Capabilities where
  values : ValueCapabilities
  andComplement : Bool
  signedExtract : Nat → Nat → Bool

-- The names use disjoint symbolic ranges for FRs, tag words and local
-- temporaries. No number denotes a host machine register.
private def arg : Value → ValueArgument
  | .literal word => .constant word
  | .register r => .temporary r.toNat
  | .gr r => .gr r.toFin
  | .grNat row => .packedNaT row
  | .tag tag row => .temporary (128 + row * 4 + match tag with
      | .nat => 0 | .sig => 1 | .extended => 2 | .integerOrigin => 3)
  | .psr => .temporary 136
  | .scratch site => .temporary (137 + site)

inductive IR where
  | value (op : IrValueInsn)
  | andc (dst a b : ValueArgument)
  | setcondNe (dst src : ValueArgument)
  | stI64 (offset : IA64FpMemory.Offset) (src : ValueArgument)
  | st8I32 (offset : IA64FpMemory.Offset) (src : BitVec 32)
  deriving DecidableEq

private def valueList (steps : List IrValueInsn) : List IR := steps.map IR.value

private def simple (op : IrValueOpcode) (refs : List ValueArgument) : List IR :=
  [.value ⟨op, refs⟩]

private def literal (n : Nat) : ValueArgument := .immediate (BitVec.ofNat 64 n)

private def lowerShared (emit : ValueOp × List ValueArgument → List IrValueInsn) :
    (site : Nat) → Primitive → List IR
  | _, .move dst src => if arg dst = arg src then [] else simple .mov [arg dst, arg src]
  | _, .bnot dst src => valueList (emit (.not, [arg dst, arg src]))
  | _, .band dst a b => valueList (emit (.and, [arg dst, arg a, arg b]))
  | site, .andc dst a b =>
    let negated := ValueArgument.temporary (200 + site)
    valueList (emit (.not, [negated, arg b])) ++ valueList (emit (.and, [arg dst, arg a, negated]))
  | _, .xor dst a b => valueList (emit (.xor, [arg dst, arg a, arg b]))
  | _, .or dst a b => valueList (emit (.or, [arg dst, arg a, arg b]))
  | _, .shli dst src amount => valueList (emit (.shli, [arg dst, arg src, literal amount]))
  | _, .shri dst src amount => valueList (emit (.shri, [arg dst, arg src, literal amount]))
  | _, .andi dst src mask => valueList (emit (.andi, [arg dst, arg src, .immediate mask]))
  | _, .ori dst src mask => valueList (emit (.ori, [arg dst, arg src, .immediate mask]))
  | _, .xori dst src mask => valueList (emit (.xori, [arg dst, arg src, .immediate mask]))
  | _, .signShift dst src count =>
      if count = 0 then
        if arg dst = arg src then [] else simple .mov [arg dst, arg src]
      else simple .sar [arg dst, arg src, .constant (BitVec.ofNat 64 count)]
  | _, .signExtract31 dst src => simple .sextract [arg dst, arg src, literal 31, literal 1]
  | _, .unsigned32 dst src => valueList (emit (.ext32u, [arg dst, arg src]))
  | _, .depositHigh32 dst base src =>
      simple .deposit [arg dst, arg base, arg src, literal 32, literal 32]
  | _, .isNonzero dst src => [.setcondNe (arg dst) (arg src)]
  | _, .selectNonzero dst test yes no => valueList
      (emit (.select .ne, [arg dst, arg test, .constant 0, arg yes, arg no]))
  | _, .storeIntegerOrigin reg src => [.stI64 (IA64FpMemory.integerOrigin reg) (arg src)]
  | _, .setRotatingLive => [.st8I32 IA64FpMemory.rotatingLive 1]

private def sx (dst src : ValueArgument) (ofs n : Nat) := simple .sextract [dst, src, literal ofs, literal n]
private def shift (op : IrValueOpcode) (dst src : ValueArgument) (n : Nat) :=
  simple op [dst, src, .constant (BitVec.ofNat 64 n)]

private def cSignedExtract (caps : Capabilities) (dst src : ValueArgument) (ofs n : Nat) : List IR :=
  if ofs + n = 64 then shift .sar dst src (64 - n)
  else if caps.signedExtract ofs n then sx dst src ofs n
  else if caps.signedExtract 0 (ofs + n) then
    sx dst src 0 (ofs + n) ++ shift .sar dst dst ofs
  else if caps.signedExtract 0 n then shift .shr dst src ofs ++ sx dst dst 0 n
  else shift .shl dst src (64 - n - ofs) ++ shift .sar dst dst (64 - n)

private def referenceSignedExtract (caps : Capabilities) (dst src : ValueArgument) : List IR :=
  if caps.signedExtract 31 1 then sx dst src 31 1
  else if caps.signedExtract 0 32 then sx dst src 0 32 ++ shift .sar dst dst 31
  else if caps.signedExtract 0 1 then shift .shr dst src 31 ++ sx dst dst 0 1
  else shift .shl dst src 32 ++ shift .sar dst dst 63

def cPrimitive (caps : Capabilities) (site : Nat) (op : Primitive) : List IR :=
  match op with
  | .andc dst left right =>
    if caps.andComplement then [.andc (arg dst) (arg left) (arg right)]
    else lowerShared (IA64Alu.cIrValue caps.values) site op
  | .signExtract31 dst src => cSignedExtract caps (arg dst) (arg src) 31 1
  | _ => lowerShared (IA64Alu.cIrValue caps.values) site op

def expectedPrimitive (caps : Capabilities) (site : Nat) (op : Primitive) : List IR :=
  match op with
  | .andc dst left right =>
    if caps.andComplement then [.andc (arg dst) (arg left) (arg right)]
    else lowerShared (IA64Alu.irValueSpec caps.values) site op
  | .signExtract31 dst src => referenceSignedExtract caps (arg dst) (arg src)
  | _ => lowerShared (IA64Alu.irValueSpec caps.values) site op

private theorem signedExtract_matches (caps : Capabilities) (dst src : ValueArgument) :
    cSignedExtract caps dst src 31 1 = referenceSignedExtract caps dst src := rfl

theorem primitive_matches (caps : Capabilities) (site : Nat) (op : Primitive) :
    cPrimitive caps site op = expectedPrimitive caps site op := by
  have shared : IA64Alu.cIrValue caps.values = IA64Alu.irValueSpec caps.values :=
    funext (IA64Alu.irValue_match caps.values)
  cases op <;> simp only [cPrimitive, expectedPrimitive, shared, signedExtract_matches]

end IA64FpBitwise
