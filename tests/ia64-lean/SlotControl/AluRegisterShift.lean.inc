/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

inductive RegisterShiftOpcode where
  | SHL | SHRU | SHR
  deriving DecidableEq

inductive RegisterShiftProgram where
  | checkedResult (shift : IrValueOpcode) (cond : ValueCond) (mask bound overflow : Word)
  | clampedCount (cond : ValueCond) (bound maximum : Word)

def registerShiftFormat : RegisterShiftOpcode → Form
  | .SHL => .iShift 3 true false
  | .SHRU => .iShift 3 false true
  | .SHR => .iShift 3 false false

def registerShiftDecode : RegisterShiftOpcode → Word → Word → Word → BitVec 2 → Observation
  | .SHL => bundleSHL
  | .SHRU => bundleSHRU
  | .SHR => bundleSHR

theorem registerShiftDecode_complete (tag : RegisterShiftOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (registerShiftFormat tag) (registerShiftDecode tag) := by
  cases tag
  · exact SHL_complete
  · exact SHRU_complete
  · exact SHR_complete

def registerShiftFields (tag : RegisterShiftOpcode) (raw : Slot) (address : Word)
    (index : BitVec 2) : IA64Tcg.Slot :=
  emittedRecord (aRecord (registerShiftFormat tag) iUnit raw address (index.zeroExtend 8))

private def shiftWithZero (caps : ValueCapabilities) (shift : IrValueOpcode)
    (dst count input : ValueArgument) : List IrValueInsn :=
  let masked := ValueArgument.temporary 0
  let partialResult := ValueArgument.temporary 1
  irValueSpec caps (.andi, [masked, count, .immediate 63]) ++
    [⟨shift, [partialResult, input, masked]⟩,
     ⟨.movcond .gtu, [dst, count, .constant 63, .constant 0, partialResult]⟩]

def registerShiftValueSpec (caps : ValueCapabilities) (tag : RegisterShiftOpcode)
    (dst count input : ValueArgument) : List IrValueInsn :=
  match tag with
  | .SHL => shiftWithZero caps .shl dst count input
  | .SHRU => shiftWithZero caps .shr dst count input
  | .SHR =>
    let limited := ValueArgument.temporary 0
    [⟨.movcond .gtu, [limited, count, .constant 63, .constant 63, count]⟩,
     ⟨.sar, [dst, input, limited]⟩]

end IA64Alu
