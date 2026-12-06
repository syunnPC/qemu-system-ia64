/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

def pgrTag (tags : BitVec 128) (reg : BitVec 32) : Bool :=
  (tags >>> reg.zeroExtend 128).getLsbD 0

def markStackDirty (tags : BitVec 128) (reg : BitVec 32) : BitVec 128 :=
  if 32 ≤ reg ∧ reg < 128 then tags ||| ((1 : BitVec 128) <<< (reg - 32).zeroExtend 128)
  else tags

-- Vol. 2 FPSR fields have six global bits and four 13-bit status fields.
def statusFieldOffset (sf : BitVec 32) : BitVec 32 :=
  match (sf.extractLsb' 0 2).toNat with
  | 0 => 6 | 1 => 19 | 2 => 32 | _ => 45

def statusControls (fpsr : Word) (sf : BitVec 32) : Word :=
  let f := fpsr >>> (statusFieldOffset sf).zeroExtend 64
  (f.extractLsb' 0 7).zeroExtend 64

def statusFlags (fpsr : Word) (sf : BitVec 32) : Word :=
  let f := fpsr >>> (statusFieldOffset sf).zeroExtend 64
  (f.extractLsb' 7 6).zeroExtend 64

def signedMagnitude (v : BitVec 32) : BitVec 32 :=
  if v.slt 0 then 0 - v else v

def rscReserved (v : Word) : Bool :=
  decide (v.extractLsb' 5 11 ≠ 0 ∨ v.extractLsb' 30 34 ≠ 0)

def pfsReserved (v : Word) : Bool :=
  decide (v.extractLsb' 38 14 ≠ 0 ∨ v.extractLsb' 58 4 ≠ 0)

def breakpointLevel (control : Word) (cpl : Byte) : Bool :=
  let mask := control.extractLsb' 56 4
  (mask >>> (cpl.extractLsb' 0 2).zeroExtend 4).getLsbD 0

def breakpointAddress (reference address mask : Word) : Bool :=
  decide (((reference ^^^ address) &&& mask) = 0)

end FunctionSpec
