/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

inductive MultiplyWordOpcode where
  | MPY4 | MPYSHL4
  deriving DecidableEq

def multiplyWordFormat : MultiplyWordOpcode → Form
  | .MPY4 => .iMajorSeven .i2 2 0 1 (some 3)
  | .MPYSHL4 => .iMajorSeven .i2 2 0 3 (some 3)

def multiplyWordDecode : MultiplyWordOpcode → Word → Word → Word → BitVec 2 → Observation
  | .MPY4 => bundleMPY4
  | .MPYSHL4 => bundleMPYSHL4

theorem multiplyWordDecode_complete (tag : MultiplyWordOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (multiplyWordFormat tag) (multiplyWordDecode tag) := by
  cases tag
  · exact MPY4_complete
  · exact MPYSHL4_complete

def multiplyWordFields (tag : MultiplyWordOpcode) (raw : Slot) (address : Word)
    (index : BitVec 2) : IA64Tcg.Slot :=
  emittedRecord (aRecord (multiplyWordFormat tag) iUnit raw address (index.zeroExtend 8))

def multiplyWordSpec (tag : MultiplyWordOpcode) (caps : ValueCapabilities)
    (dst left right : ValueArgument) : List IrValueInsn :=
  let first := ValueArgument.temporary 0
  let second := ValueArgument.temporary 1
  let product := ValueArgument.temporary 2
  let unsignedRight := irValueSpec caps (.ext32u, [second, right])
  match tag with
  | .MPY4 =>
    irValueSpec caps (.ext32u, [first, left]) ++ unsignedRight ++ [⟨.mul, [dst, first, second]⟩]
  | .MPYSHL4 =>
    irValueSpec caps (.shri, [first, left, .immediate 32]) ++ unsignedRight ++
    [⟨.mul, [product, first, second]⟩] ++ irValueSpec caps (.shli, [dst, product, .immediate 32])

end IA64Alu
