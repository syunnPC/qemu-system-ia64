/- SPDX-License-Identifier: GPL-2.0-or-later -/

def cVectorValid (v : Byte) : Bool :=
  decide (v = 0 ∨ v = 2 ∨ 16 ≤ v)

def cFrameValid (sof sol sor : BitVec 32) : Bool :=
  decide (sof.zeroExtend 64 ≤ @IA64_STACKED_GR_COUNT@ ∧ sol ≤ sof ∧ (sor <<< 3) ≤ sof)

def cPageBytes (shift : Word) : Word :=
  (1 : Word) <<< (if shift < 12 then 12 else shift)

def cItirBytes (value : Word) : Word :=
  let bits := (value >>> @IA64_ITIR_PS_SHIFT@) &&& @IA64_ITIR_PS_MASK@
  cPageBytes bits

def cGrBytes (value : Word) : Word :=
  cPageBytes ((value >>> @IA64_ITIR_PS_SHIFT@) &&& @IA64_ITIR_PS_MASK@)

def cCurrentPfs (sof sol sor gr fr pr : Byte)
    (ec psr : Word) : Word :=
  frameMarkerC sof sol sor gr fr pr ||| ((ec &&& 0x3f) <<< @IA64_PFS_PEC_SHIFT@) |||
    ((c_ia64_psr_cpl psr).zeroExtend 64 <<< @IA64_PFS_PPL_SHIFT@)

def cEntryPresent (pte : Word) : Bool :=
  (pte &&& @IA64_PTE_PRESENT@) != 0

def cRights (ar pl cpl : Byte) : Byte :=
  let r := (@IA64_TLB_R@).truncate 8
  let w := (@IA64_TLB_W@).truncate 8
  let x := (@IA64_TLB_X@).truncate 8
  let all := (@IA64_TLB_ALL@).truncate 8
  if 3 < cpl ∨ 3 < pl then 0 else
    match (ar &&& 7).toNat with
    | 0 => if cpl ≤ pl then r else 0
    | 1 => if cpl ≤ pl then r ||| x else 0
    | 2 => if cpl ≤ pl then r ||| w else 0
    | 3 => if cpl ≤ pl then all else 0
    | 4 => if pl < cpl then 0 else if cpl = 0 ∨ cpl < pl then r ||| w else r
    | 5 => if pl < cpl then 0 else if cpl = 0 then all else r ||| x
    | 6 => if pl < cpl then 0 else if cpl ≠ 0 ∧ cpl = pl then all else r ||| w
    | 7 => if cpl = 0 then r ||| x else x
    | _ => 0

def cPtePerm (pte : Word) (cpl : Byte) : Byte :=
  if cEntryPresent pte then cRights (c_ia64_pte_ar pte) (c_ia64_pte_pl pte) cpl else 0

def cProbe (psr operand : Word) : Byte :=
  let requested := (operand &&& 3).truncate 8
  let current := c_ia64_psr_cpl psr
  if requested < current then current else requested

def cTagMatch (valid : Byte) (size : Word) (entryRid queryRid : BitVec 32)
    (entryVa queryVa mask : Word) : Bool :=
  if valid = 0 ∨ size = 0 ∨ entryRid ≠ queryRid then false
  else decide (((queryVa ^^^ entryVa) &&& mask) = 0)

def cVpnMask (size : Word) : Word := @IA64_REGION7_PHYS_MASK@ &&& ~~~(size - 1)

def cPageBase (address size : Word) : Word := address &&& cVpnMask size

-- unsigned is 32 bits on supported QEMU host ABIs. Division and remainder
-- are both unsigned here. The short circuit bounds each array subscript.
def cBankTag (reg : BitVec 32) : Word :=
  (1 : Word) <<< ((reg % 64).zeroExtend 64)

def cReadTag (lo hi : Word) (reg : BitVec 32) : Bool :=
  if 1 < reg ∧ reg.zeroExtend 64 < @IA64_FR_COUNT@ then
    let bank := if reg / 64 = 0 then lo else hi
    ((bank >>> ((reg % 64).zeroExtend 64)) &&& 1) != 0
  else false

def cIsNat (lo hi : Word) (reg : BitVec 32) : Bool := cReadTag lo hi reg

def cIsInteger (lo hi : Word) (reg : BitVec 32) : Bool := cReadTag lo hi reg

def cMarkFpWrite (psr : Word) (live : Bool) (reg : BitVec 32) : Word × Bool :=
  if reg ≤ 1 then (psr, live)
  else (psr ||| (if 32 ≤ reg then @IA64_PSR_MFH@ else @IA64_PSR_MFL@),
        if 32 ≤ reg then true else live)
