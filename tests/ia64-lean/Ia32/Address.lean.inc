/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

theorem addressUsesSegmentBase_matches (segment : BitVec 8) (addseg : Bool) :
    (cAddressAddsBase segment (if addseg then 1 else 0)).getLsbD 0 =
      ((!segment.msb && (addseg || segment == 1 || decide (4 ≤ segment)))) := by
  dsimp only [cAddressAddsBase]
  bv_decide

-- A missing base or index contributes zero; their absence is decoded separately.
theorem addressSum_matches (base index displacement : BitVec 64) (scale : BitVec 8) (supported : scale < 4) :
    cAddressSum base index scale displacement =
      base + (index <<< scale) + displacement := by
  dsimp only [cAddressSum]
  bv_decide

#print axioms addressSum_matches

theorem linearAddr16_matches (base offset : BitVec 64) :
    cLinearAddr16 base offset = base.setWidth 32 + (offset.extractLsb' 0 16).setWidth 32 := by
  dsimp only [cLinearAddr16]
  bv_decide

theorem linearAddr32_matches (base offset : BitVec 64) :
    cLinearAddr32 base offset = base.setWidth 32 + offset.setWidth 32 := by
  dsimp only [cLinearAddr32]
  bv_decide

theorem segmentOffset_matches (linear : BitVec 32) (base : BitVec 64) :
    cUnsegmentedOffset linear base = linear - base.setWidth 32 := by
  dsimp only [cUnsegmentedOffset]
  bv_decide

theorem segmentLast_matches (offset size : BitVec 32) :
    cLastOffset offset size = offset + size - 1 := by
  dsimp only [cLastOffset]
  bv_decide

#print axioms addressUsesSegmentBase_matches
#print axioms linearAddr16_matches
#print axioms linearAddr32_matches
#print axioms segmentOffset_matches
#print axioms segmentLast_matches

def addressParts (modrm sib : BitVec 8) (displacement : BitVec 32) (address32 : Bool) : BitVec 64 :=
  let mode := modrm.extractLsb' 6 2
  let rm := modrm.extractLsb' 0 3
  let hasSib := address32 && rm == 4
  let sibIndex := sib.extractLsb' 3 3
  let offset8 := (displacement.extractLsb' 0 8).signExtend 32
  let offset16 := (displacement.extractLsb' 0 16).signExtend 32
  let base32 := if hasSib then sib.extractLsb' 0 3 else rm
  let absolute32 := address32 && mode == 0 && base32 == 5
  let absolute16 := !address32 && mode == 0 && rm == 6
  let base16 : BitVec 4 :=
    if rm == 0 || rm == 1 || rm == 7 then 3
    else if rm == 2 || rm == 3 || rm == 6 then 5
    else if rm == 4 then 6 else 7
  let index16 : BitVec 4 :=
    if rm == 0 || rm == 2 then 6
    else if rm == 1 || rm == 3 then 7 else 0xf
  let scale := if hasSib then sib.extractLsb' 6 2 else 0#2
  let base :=
    if address32 then (if absolute32 then 0xf else base32.setWidth 4)
    else (if absolute16 then 0xf else base16)
  let index :=
    if address32 then (if hasSib && sibIndex != 4 then sibIndex.setWidth 4 else 0xf)
    else index16
  let useStack := base == 5 || base == 4
  let count : BitVec 3 :=
    (if hasSib then 1 else 0) +
      (if mode == 1 then 1 else if mode == 2 || absolute16 || absolute32 then
        (if address32 then 4 else 2) else 0)
  let offset :=
    if mode == 1 then offset8
    else if address32 && (mode == 2 || absolute32) then displacement
    else if mode == 2 then offset16
    else if absolute16 then (displacement.extractLsb' 0 16).setWidth 32 else 0
  if mode = 3 then 0
  else 0#15 ++ count ++ scale ++ index ++ base ++ (if useStack then 2#3 else 3#3) ++ 1#1 ++ offset

theorem addressParts_matches (modrm sib : BitVec 8) (displacement : BitVec 32) (address32 : Bool) :
    cAddressParts modrm sib displacement (if address32 then 1 else 0) =
      addressParts modrm sib displacement address32 := by
  dsimp only [cAddressParts, addressParts]
  bv_decide

#print axioms addressParts_matches

def segmentUpper (descriptor : BitVec 32) : BitVec 32 :=
  if descriptor.getLsbD 22 then 0xffffffff else 0xffff

theorem segmentUpper_matches (descriptor : BitVec 32) :
    cSegmentUpper descriptor = segmentUpper descriptor := by
  dsimp only [cSegmentUpper, segmentUpper]
  bv_decide

def cSegmentFault (flags : BitVec 32) (cr0 : BitVec 64) (hflags desc limit linear : BitVec 32)
    (base : BitVec 64) (segment size access : BitVec 8) : BitVec 32 :=
  let offset := cUnsegmentedOffset linear base
  let last := cLastOffset offset (size.setWidth 32)
  let upper := cSegmentUpper desc
  cSegmentVector flags cr0 hflags desc segment size access
    (if offset ≤ limit then 1 else 0) (if offset ≤ upper then 1 else 0)
    (if last < offset then 1 else 0) (if last ≤ upper then 1 else 0)
    (if last ≤ limit then 1 else 0) (if limit = 0xffffffff then 1 else 0)

def segmentFault (flags : BitVec 32) (cr0 : BitVec 64) (hflags desc limit linear : BitVec 32)
    (base : BitVec 64) (segment size access : BitVec 8) : BitVec 32 :=
  let offset := linear - base.setWidth 32
  let last := offset + size.setWidth 32 - 1
  let upper := segmentUpper desc
  segmentVector flags cr0 hflags desc segment size access
    (decide (offset ≤ limit)) (decide (offset ≤ upper))
    (decide (last < offset)) (decide (last ≤ upper)) (decide (last ≤ limit))
    (decide (limit = 0xffffffff))

theorem segmentFault_matches (flags : BitVec 32) (cr0 : BitVec 64) (hflags desc limit linear : BitVec 32)
    (base : BitVec 64) (segment size access : BitVec 8) :
    cSegmentFault flags cr0 hflags desc limit linear base segment size access =
      segmentFault flags cr0 hflags desc limit linear base segment size access := by
  let offset := linear - base.setWidth 32
  let last := offset + size.setWidth 32 - 1
  let upper := segmentUpper desc
  simpa only [cSegmentFault, segmentFault, segmentOffset_matches, segmentLast_matches,
    segmentUpper_matches, decide_eq_true_eq, offset, last, upper] using
    (segmentVector_matches flags cr0 hflags desc segment size access
      (decide (offset ≤ limit)) (decide (offset ≤ upper)) (decide (last < offset))
      (decide (last ≤ upper)) (decide (last ≤ limit)) (decide (limit = 0xffffffff)))

#print axioms segmentUpper_matches
#print axioms segmentFault_matches

end IA64.IA32Logic
