/- SPDX-License-Identifier: GPL-2.0-or-later -/

def cPgrTag (lo hi : Word) (p : BitVec 32) : Bool :=
  let chunk := if p / 64 = 0 then lo else hi
  ((chunk >>> (p % 64).zeroExtend 64) &&& 1) != 0

def cMarkStackDirty (lo hi : Word) (reg : BitVec 32) : BitVec 128 :=
  if @IA64_STACKED_GR_BASE@ ≤ reg.zeroExtend 64 ∧ reg.zeroExtend 64 < @IA64_GR_COUNT@ then
    let bit := reg - (@IA64_STACKED_GR_BASE@).truncate 32
    let mask := (1 : Word) <<< (bit % 64).zeroExtend 64
    if bit / 64 = 0 then hi ++ (lo ||| mask) else (hi ||| mask) ++ lo
  else hi ++ lo

def cSfShift (sf : BitVec 32) : BitVec 32 :=
  (@IA64_FPSR_SF0_SHIFT@).truncate 32 + (sf &&& 3) * (@IA64_FPSR_SF_BITS@).truncate 32

def cSfControls (fpsr : Word) (sf : BitVec 32) : Word :=
  (fpsr >>> (cSfShift sf).zeroExtend 64) &&& @IA64_FPSR_SF_CONTROLS_MASK@

def cSfFlags (fpsr : Word) (sf : BitVec 32) : Word :=
  (fpsr >>> (cSfShift sf + (@IA64_FPSR_SF_FLAGS_SHIFT@).truncate 32).zeroExtend 64) &&&
    @IA64_FPSR_SF_FLAGS_MASK@

def cSignedMagnitude (v : BitVec 32) : BitVec 32 :=
  if (v &&& ((1 : BitVec 32) <<< 31)) ≠ 0 then -v else v

def cRscReserved (v : Word) : Bool := (v &&& ~~~@0x1fULL | (0x3fffULL << IA64_RSC_LOADRS_SHIFT)@) != 0

def cPfsReserved (v : Word) : Bool :=
  decide ((v &&& (0xf <<< 58)) ≠ 0 ∨ (v &&& (0x3fff <<< 38)) ≠ 0)

def cBreakpointLevel (control : Word) (cpl : Byte) : Bool :=
  (control &&& ((1 : Word) <<< (56 + (cpl.zeroExtend 64 &&& 3)))) != 0

def cBreakpointAddress (reference address mask : Word) : Bool :=
  decide ((reference &&& mask) = (address &&& mask))
