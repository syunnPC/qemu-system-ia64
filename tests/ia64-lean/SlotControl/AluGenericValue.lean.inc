/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

inductive ValueArgument where
  | gr (index : IA64Tcg.Reg)
  | pr (index : IA64Tcg.Predicate)
  | constant (word : BitVec 64)
  | immediate (word : BitVec 64)
  | temporary (number : Nat)
  | natTemporary (number : Nat)
  | packedNaT (word : Nat)
  | stackedDirty (word : Nat)
  deriving DecidableEq

inductive IrValueOpcode where
  | mov | add | sub | and | or | xor | shl | shr | not | extract
  | movcond (condition : ValueCond)
  | deposit
  | sar | sextract | ctpop | ctpopCall | clz | clzCall | mul
  deriving DecidableEq

structure IrValueInsn where
  opcode : IrValueOpcode
  arguments : List ValueArgument
  deriving DecidableEq

-- These are only capability queries made while constructing generic IR.
-- The extract queries under this contract always have offset zero.
structure ValueCapabilities where
  supportsNot : Bool
  supportsLowExtract : Nat → Bool

private def one (op : IrValueOpcode) (args : List ValueArgument) : List IrValueInsn :=
  [⟨op, args⟩]

private def moveSpec (out input : ValueArgument) : List IrValueInsn :=
  if out = input then [] else one .mov [out, input]

private def constantBinary (op : IrValueOpcode) (out input : ValueArgument)
    (word : BitVec 64) : List IrValueInsn :=
  one op [out, input, .constant word]

private def zeroFold (op : IrValueOpcode) (out input : ValueArgument)
    (word : BitVec 64) : List IrValueInsn :=
  if word = 0 then moveSpec out input else constantBinary op out input word

-- Only called on a mask below all ones. Its first unset low bit is the
-- extract width for a contiguous low mask.
def firstUnset (mask : BitVec 64) : Nat :=
  ((List.range 64).find? fun bit => !mask.getLsbD bit).getD 64

private def andImmediate (caps : ValueCapabilities) (out input : ValueArgument)
    (mask : BitVec 64) : List IrValueInsn :=
  if mask = 0 then moveSpec out (.constant 0)
  else if mask = -1 then moveSpec out input
  else
    let width := firstUnset mask
    if (mask &&& (mask + 1)) = 0 ∧ caps.supportsLowExtract width then
      one .extract [out, input, .immediate 0, .immediate (BitVec.ofNat 64 width)]
    else constantBinary .and out input mask

def irValueSpec (caps : ValueCapabilities) : ValueOp × List ValueArgument → List IrValueInsn
  | (.add, [out, x, y]) => one .add [out, x, y]
  | (.sub, [out, x, y]) => one .sub [out, x, y]
  | (.and, [out, x, y]) => one .and [out, x, y]
  | (.or, [out, x, y]) => one .or [out, x, y]
  | (.xor, [out, x, y]) => one .xor [out, x, y]
  | (.movi, [out, .immediate word]) => moveSpec out (.constant word)
  | (.addi, [out, x, .immediate word]) => zeroFold .add out x word
  | (.subi, [out, x, .immediate word]) => zeroFold .add out x (-word)
  | (.shli, [out, x, .immediate word]) => zeroFold .shl out x word
  | (.shri, [out, x, .immediate word]) => zeroFold .shr out x word
  | (.andi, [out, x, .immediate word]) => andImmediate caps out x word
  | (.ori, [out, x, .immediate word]) =>
    if word = -1 then moveSpec out (.constant word) else zeroFold .or out x word
  | (.xori, [out, x, .immediate word]) =>
    if word = -1 ∧ caps.supportsNot then one .not [out, x] else zeroFold .xor out x word
  | (.not, [out, x]) =>
    if caps.supportsNot then one .not [out, x] else constantBinary .xor out x (-1)
  | (.ext32u, [out, x]) =>
    if caps.supportsLowExtract 32 then one .extract [out, x, .immediate 0, .immediate 32]
    else constantBinary .and out x 0xffffffff
  | (.select cond, [out, a, b, x, y]) => one (.movcond cond) [out, a, b, x, y]
  | (.depositBit, [out, base, bit, .immediate pos]) => one .deposit [out, base, bit, .immediate pos, .immediate 1]
  | _ => []

end IA64Alu
