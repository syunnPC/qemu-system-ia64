/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

inductive BitfieldOpcode where
  | SHRP_IMM | EXTR | EXTRU | DEPZ | DEPZ_IMM | DEP
  deriving DecidableEq

def bitfieldFormat : BitfieldOpcode → Form
  | .SHRP_IMM => .iBitfield .i10
  | .EXTR => .iBitfield (.i11 true)
  | .EXTRU => .iBitfield (.i11 false)
  | .DEPZ => .iBitfield .i12
  | .DEPZ_IMM => .iBitfield .i13
  | .DEP => .iBitfield .i15

def bitfieldDecode : BitfieldOpcode → Word → Word → Word → BitVec 2 → Observation
  | .SHRP_IMM => bundleSHRP_IMM
  | .EXTR => bundleEXTR
  | .EXTRU => bundleEXTRU
  | .DEPZ => bundleDEPZ
  | .DEPZ_IMM => bundleDEPZ_IMM
  | .DEP => bundleDEP

theorem bitfieldDecode_complete (tag : BitfieldOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (bitfieldFormat tag) (bitfieldDecode tag) := by
  cases tag
  · exact SHRP_IMM_complete
  · exact EXTR_complete
  · exact EXTRU_complete
  · exact DEPZ_complete
  · exact DEPZ_IMM_complete
  · exact DEP_complete

def bitfieldFields (tag : BitfieldOpcode) (raw : Slot) (address : Word)
    (index : BitVec 2) : IA64Tcg.Slot :=
  emittedRecord (aRecord (bitfieldFormat tag) iUnit raw address (index.zeroExtend 8))

private def fieldPosition (packed : Word) : Word := (packed.extractLsb' 0 6).zeroExtend 64
private def extractLength (packed : Word) : Word := (packed.extractLsb' 6 58).zeroExtend 64
private def depositZeroLength (packed : Word) : Word := (packed.extractLsb' 6 7).zeroExtend 64
private def depositLength (packed : Word) : Word := (packed.extractLsb' 6 6).zeroExtend 64

private def fitField (pos len : Word) : Word := if len ≤ 64 - pos then len else 64 - pos
private def lowField (len : Word) : Word := (1#64 <<< len) - 1
private def depositZeroMask (pos len : Word) : Word := lowField (fitField pos len) <<< pos

private def genericBinary (op : IrValueOpcode) (dst src1 src2 : ValueArgument) : List IrValueInsn :=
  [⟨op, [dst, src1, src2]⟩]

private def genericImm (caps : ValueCapabilities) (op : ValueOp) (dst src : ValueArgument)
    (value : Word) : List IrValueInsn :=
  irValueSpec caps (op, [dst, src, .immediate value])

private def genericConstant (caps : ValueCapabilities) (dst : ValueArgument)
    (value : Word) : List IrValueInsn :=
  irValueSpec caps (.movi, [dst, .immediate value])

def bitfieldValueSpec (caps : ValueCapabilities) (tag : BitfieldOpcode)
    (dst left right : ValueArgument) (bits : Word) : List IrValueInsn :=
  let pos := fieldPosition bits
  match tag with
  | .SHRP_IMM =>
    let low := ValueArgument.temporary 0
    let high := ValueArgument.temporary 1
    if pos = 0 then
      if dst = right then [] else [⟨.mov, [dst, right]⟩]
    else
      genericImm caps .shri low right pos ++ genericImm caps .shli high left (64 - pos) ++
      genericBinary .or dst low high
  | .EXTRU | .DEPZ =>
    let mask := ValueArgument.temporary 0
    let shifted := ValueArgument.temporary 1
    let (op, source, bits) := if tag = .EXTRU then
      (ValueOp.shri, right, lowField (fitField pos (extractLength bits)))
      else (.shli, left, depositZeroMask pos (depositZeroLength bits))
    genericConstant caps mask bits ++ genericImm caps op shifted source pos ++
      genericBinary .and dst shifted mask
  | .DEPZ_IMM =>
    let immediate := (bits.extractLsb' 13 8).signExtend 64
    genericConstant caps dst ((immediate <<< pos) &&& depositZeroMask pos (depositZeroLength bits))
  | .EXTR =>
    let position := ValueArgument.temporary 0
    let length := ValueArgument.temporary 1
    let payload := ValueArgument.temporary 2
    let sign := ValueArgument.temporary 3
    let mask := ValueArgument.temporary 4
    let available := fitField pos (extractLength bits)
    genericConstant caps position pos ++ genericConstant caps length available ++
    genericBinary .shr payload right position ++ genericConstant caps mask (lowField available) ++
    genericBinary .and payload payload mask ++ genericImm caps .addi length length (-1) ++
    genericConstant caps sign 1 ++ genericBinary .shl sign sign length ++
    genericBinary .xor payload payload sign ++ genericBinary .sub dst payload sign
  | .DEP =>
    let mask := ValueArgument.temporary 0
    let position := ValueArgument.temporary 1
    let length := ValueArgument.temporary 2
    let preserved := ValueArgument.temporary 3
    let inserted := ValueArgument.temporary 4
    let complement := irValueSpec caps (.not, [mask, mask])
    genericConstant caps position pos ++ genericConstant caps length (depositLength bits) ++
    genericConstant caps mask 1 ++ genericBinary .shl mask mask length ++
    genericImm caps .addi mask mask (-1) ++ genericBinary .shl mask mask position ++
    complement ++ genericBinary .and preserved right mask ++ complement ++
    genericBinary .shl inserted left position ++ genericBinary .and inserted inserted mask ++
    genericBinary .or dst preserved inserted

end IA64Alu
