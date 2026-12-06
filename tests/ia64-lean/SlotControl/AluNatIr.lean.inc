/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

private def bindNaTArg : PackedNaTArg → ValueArgument
  | .word index => .packedNaT index
  | .temp index => .natTemporary index
  | .constant value => .constant value

def bindNaTOp : PackedNaTOp → ValueOp × List ValueArgument
  | .dirty (.ori dst src mask) => (.ori, [.stackedDirty dst, .stackedDirty src, .immediate mask])
  | .andi dst src mask => (.andi, [bindNaTArg dst, bindNaTArg src, .immediate mask])
  | .ori dst src mask => (.ori, [bindNaTArg dst, bindNaTArg src, .immediate mask])
  | .shri dst src shift => (.shri, [bindNaTArg dst, bindNaTArg src, .immediate (BitVec.ofNat 64 shift)])
  | .or dst a b => (.or, [bindNaTArg dst, bindNaTArg a, bindNaTArg b])
  | .testSelect dst test mask on off =>
    (.select .tstne, [bindNaTArg dst, bindNaTArg test, .constant mask, bindNaTArg on, bindNaTArg off])

  | .deposit dst base bit position =>
    (.depositBit, [bindNaTArg dst, bindNaTArg base, bindNaTArg bit, .immediate (BitVec.ofNat 64 position)])
  | .conditionalWrite qp source =>
    (.select .ne, [.packedNaT 0, .pr qp, .constant 0, bindNaTArg source, .packedNaT 0])

end IA64Alu
