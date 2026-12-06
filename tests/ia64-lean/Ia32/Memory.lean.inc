/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

def scalarAlignment (psr : BitVec 64) (flags : BitVec 32) (cr0 : BitVec 64)
    (hflags : BitVec 32) (addr : BitVec 64) (size : BitVec 8) : BitVec 32 :=
  let enabled := psr.getLsbD 3 || (flags.getLsbD 18 && cr0.getLsbD 18 &&
    hflags.extractLsb' 0 2 == 3)
  let misaligned := (size == 2 && addr.getLsbD 0) ||
    (size == 4 && addr.extractLsb' 0 2 != 0)
  if enabled && misaligned then 17 else 0

theorem scalarAlignment_matches (psr : BitVec 64) (flags : BitVec 32) (cr0 : BitVec 64)
    (hflags : BitVec 32) (addr : BitVec 64) (size : BitVec 8)
    (scalar : size = 1 ∨ size = 2 ∨ size = 4) :
    cScalarAlignment psr flags cr0 hflags addr size = scalarAlignment psr flags cr0 hflags addr size := by
  dsimp only [cScalarAlignment, scalarAlignment]
  bv_decide

#print axioms scalarAlignment_matches

def segmentVector (flags : BitVec 32) (cr0 : BitVec 64)
    (hflags descriptor : BitVec 32) (seg size access : BitVec 8)
    (withinLower offsetWithinUpper wrap lastWithinUpper lastWithinLimit fullLimit : Bool) : BitVec 32 :=
  let code := descriptor.getLsbD 11
  let down := !code && descriptor.getLsbD 10
  let big := descriptor.getLsbD 22
  let vm := flags.getLsbD 17
  let validDescriptor := descriptor.getLsbD 8 && descriptor.getLsbD 12 && descriptor.getLsbD 15
  let validOffset :=
    if down then !withinLower && offsetWithinUpper && !wrap && lastWithinUpper
    else withinLower && (if wrap then fullLimit else lastWithinLimit)
  let validType := (!access.getLsbD 0 || !code || descriptor.getLsbD 9) &&
    (!access.getLsbD 1 || (!code && descriptor.getLsbD 9))
  let permitted :=
    if seg = 1 then !down && (!vm || !big) && (!cr0.getLsbD 0 || vm || validType)
    else (!vm || (!big && !down)) && validType &&
      (seg != 2 || descriptor.extractLsb' 13 2 == hflags.extractLsb' 0 2)
  if size = 0 ∨ 5 < seg then 0
  else if validDescriptor && validOffset && permitted then 0
  else if seg = 2 then 12 else 13

theorem segmentVector_matches (flags : BitVec 32) (cr0 : BitVec 64)
    (hflags descriptor : BitVec 32) (seg size access : BitVec 8)
    (withinLower offsetWithinUpper wrap lastWithinUpper lastWithinLimit fullLimit : Bool) :
    cSegmentVector flags cr0 hflags descriptor seg size access
      (if withinLower then 1 else 0) (if offsetWithinUpper then 1 else 0)
      (if wrap then 1 else 0) (if lastWithinUpper then 1 else 0)
      (if lastWithinLimit then 1 else 0) (if fullLimit then 1 else 0) =
    segmentVector flags cr0 hflags descriptor seg size access
      withinLower offsetWithinUpper wrap lastWithinUpper lastWithinLimit fullLimit := by
  dsimp only [cSegmentVector, segmentVector]
  bv_decide

#print axioms segmentVector_matches

def lockOutcome (dcr psr : BitVec 64) (flags : BitVec 32) (cr0 : BitVec 64)
    (hflags : BitVec 32) (linear : BitVec 64) (size : BitVec 3) (writeback : Bool) : BitVec 32 :=
  let addr := linear.extractLsb' 0 3
  let crosses := (addr.setWidth 4 : BitVec 4) + size.setWidth 4 > 8
  if !dcr.getLsbD 2 || (writeback && !crosses) then 0
  else if scalarAlignment psr flags cr0 hflags linear (size.setWidth 8) = 17 then 17
  else 0x104

theorem lockOutcome_matches (dcr psr : BitVec 64) (flags : BitVec 32) (cr0 : BitVec 64)
    (hflags : BitVec 32) (linear : BitVec 64) (size : BitVec 3) (writeback : Bool)
    (scalar : size = 1 ∨ size = 2 ∨ size = 4) :
    cLockOutcome dcr psr flags cr0 hflags linear size (if writeback then 1 else 0) =
      lockOutcome dcr psr flags cr0 hflags linear size writeback := by
  dsimp only [cLockOutcome, lockOutcome, scalarAlignment]
  bv_decide

#print axioms lockOutcome_matches

def memoryPlan (memory : BitVec 3) (width : BitVec 2) (locked : Bool) : BitVec 32 :=
  let read := memory.getLsbD 1 || memory.getLsbD 2 || (memory.getLsbD 0 && locked)
  let write := memory.getLsbD 0
  let size : BitVec 8 := if memory = 0 then 0 else (1 : BitVec 8) <<< width.setWidth 8
  0#16 ++ size ++ 0#6 ++ (if write then 1#1 else 0#1) ++ (if read then 1#1 else 0#1)

theorem memoryPlan_matches (memory : BitVec 3) (width : BitVec 2) (locked : Bool) :
    cMemoryPlan memory width (if locked then 1 else 0) = memoryPlan memory width locked := by
  dsimp only [cMemoryPlan, memoryPlan]
  bv_decide

#print axioms memoryPlan_matches

end IA64.IA32Logic
