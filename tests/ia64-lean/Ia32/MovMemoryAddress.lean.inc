/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

structure MovAddress where
  linear : BitVec 32
  segment : BitVec 3
  deriving DecidableEq

private def addressSegment (override : BitVec 8) (parts : BitVec 64) : BitVec 3 :=
  if override.msb then parts.extractLsb' 33 3 else override.setWidth 3

def cMovLinearAddress (gprs segBases : BitVec 3 → BitVec 64) (addseg code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8) (displacement : BitVec 32) : MovAddress :=
  let scan := processPrefixes cPrefixStep prefixes 0xff00
  let address32 := code32 != scan.getLsbD 4
  let parts := cAddressParts modrm sib displacement (if address32 then 1 else 0)
  let moffs := 0xa0 ≤ raw && raw ≤ 0xa3
  let segment := addressSegment (scan.extractLsb' 8 8) (if moffs then (3#64 <<< 33) else parts)
  let offset := if moffs then displacement.zeroExtend 64 else cEffectiveOffset gprs parts
  let useBase := (cAddressAddsBase (segment.zeroExtend 8) (if addseg then 1 else 0)).getLsbD 0
  let base := if useBase then segBases segment else 0
  ⟨if address32 then cLinearAddr32 base offset else cLinearAddr16 base offset, segment⟩

def movLinearAddressSpec (gprs segBases : BitVec 3 → BitVec 64) (addseg code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8) (displacement : BitVec 32) : MovAddress :=
  let scan := processPrefixes prefixStep prefixes 0xff00
  let address32 := code32 != scan.getLsbD 4
  let parts := addressParts modrm sib displacement address32
  let moffs := 0xa0 ≤ raw && raw ≤ 0xa3
  let override := scan.extractLsb' 8 8
  let segment :=
    if override.msb then (if moffs then 3 else parts.extractLsb' 33 3) else override.setWidth 3
  let offset := if moffs then displacement.zeroExtend 64 else effectiveOffsetSpec gprs parts
  let contribution :=
    if addseg || segment == 1 || decide (4 ≤ segment) then (segBases segment).setWidth 32 else 0
  ⟨contribution + (if address32 then offset.setWidth 32 else (offset.extractLsb' 0 16).setWidth 32), segment⟩

private theorem movAddressHasBase (segment : BitVec 3) (addseg : Bool) :
    (cAddressAddsBase (segment.zeroExtend 8) (if addseg then 1 else 0)).getLsbD 0 =
      (addseg || segment == 1 || decide (4 ≤ segment)) := by
  rw [addressUsesSegmentBase_matches]
  bv_decide

private theorem movMoffsSegment (moffs : Bool) (parts : BitVec 64) :
    (if moffs then (3#64 <<< 33) else parts).extractLsb' 33 3 =
      if moffs then 3 else parts.extractLsb' 33 3 := by
  cases moffs
  · rfl
  · simp only [if_true]
    decide

private theorem setWidthIf (enabled : Bool) (base : BitVec 64) :
    (if enabled then base else 0).setWidth 32 = if enabled then base.setWidth 32 else 0 := by
  cases enabled <;> rfl

theorem movLinearAddress_matches (gprs segBases : BitVec 3 → BitVec 64) (addseg code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8) (displacement : BitVec 32) :
    cMovLinearAddress gprs segBases addseg code32 prefixes raw modrm sib displacement =
      movLinearAddressSpec gprs segBases addseg code32 prefixes raw modrm sib displacement := by
  simp only [cMovLinearAddress, movLinearAddressSpec, processPrefixes_matches, addressParts_matches,
    addressSegment, movAddressHasBase, effectiveOffset_matches, movMoffsSegment]
  cases (code32 != (processPrefixes prefixStep prefixes 0xff00).getLsbD 4) <;>
    simp only [Bool.false_eq_true, if_false, if_true,
      linearAddr16_matches, linearAddr32_matches, setWidthIf]

end IA64.IA32Logic

namespace IA64.IA32Logic

open IA64GenericTail (Abi Ref)
open IA64HelperEmitters (Host)
open TcgMemory.ScalarPublication (Options)

structure MovMemoryLayout where
  resolved : MovAddress
  baseTemp : Ref
  ops : List MemoryMovePublished
  deriving DecidableEq

def cMovMemoryAddressed (host : Host) (abi : Abi) (site : Nat) (addr : Ref)
    (mmu : BitVec 5) (cap : Options) (extract32 addseg code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8) (displacement : BitVec 32)
    (gprs segBases : BitVec 3 → BitVec 64) : Option MovMemoryLayout :=
  let address := cMovLinearAddress gprs segBases addseg code32 prefixes raw modrm sib displacement
  (cMovMemoryPublication host abi site addr (address.segment.zeroExtend 32) mmu cap
    extract32 code32 prefixes raw modrm).map fun ops => ⟨address, addr, ops⟩

def movMemoryAddressedSpec (abi : Abi) (site : Nat) (addr : Ref)
    (mmu : BitVec 5) (cap : Options) (extract32 addseg code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8) (displacement : BitVec 32)
    (gprs segBases : BitVec 3 → BitVec 64) : Option MovMemoryLayout :=
  let address := movLinearAddressSpec gprs segBases addseg code32 prefixes raw modrm sib displacement
  (expectedMovMemoryPublication abi site addr (address.segment.zeroExtend 32) mmu cap
    extract32 code32 prefixes raw modrm).map fun ops => ⟨address, addr, ops⟩

theorem movMemoryAddressed_matches (host : Host) (abi : Abi) (site : Nat) (addr : Ref)
    (mmu : BitVec 5) (cap : Options) (extract32 addseg code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8) (displacement : BitVec 32)
    (gprs segBases : BitVec 3 → BitVec 64)
    (legal : flagLegacyPrefixes prefixes) (fits : prefixes.length + 7 ≤ 15) :
    cMovMemoryAddressed host abi site addr mmu cap extract32 addseg code32 prefixes raw modrm sib
      displacement gprs segBases =
    movMemoryAddressedSpec abi site addr mmu cap extract32 addseg code32 prefixes raw modrm sib
      displacement gprs segBases := by
  simp only [cMovMemoryAddressed, movMemoryAddressedSpec, movLinearAddress_matches,
    movMemoryPublication_matches host abi site addr _ mmu cap extract32 code32 prefixes raw modrm legal fits]

theorem movMemoryAddressRoute :
((∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (addr : IA64GenericTail.Ref)
  (seg : BitVec 32) (mmu : Nat) (extract32 code32 : Bool) (prefixes : List (BitVec 8))
  (raw modrm : BitVec 8),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cMovMemorySequence host abi site addr seg mmu extract32 code32 prefixes raw modrm =
      expectedMovMemorySequence abi site addr seg mmu extract32 code32 prefixes raw modrm) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (addr : IA64GenericTail.Ref)
  (seg : BitVec 32) (mmu : BitVec 5) (cap : TcgMemory.ScalarPublication.Options)
  (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm : BitVec 8),
  flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cMovMemoryPublication host abi site addr seg mmu cap extract32 code32 prefixes raw modrm =
      expectedMovMemoryPublication abi site addr seg mmu cap extract32 code32 prefixes raw modrm)) ∧
(∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (addr : IA64GenericTail.Ref)
    (mmu : BitVec 5) (cap : TcgMemory.ScalarPublication.Options) (extract32 addseg code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm sib : BitVec 8) (displacement : BitVec 32)
    (gprs segBases : BitVec 3 → BitVec 64),
    flagLegacyPrefixes prefixes → prefixes.length + 7 ≤ 15 →
    cMovMemoryAddressed host abi site addr mmu cap extract32 addseg code32 prefixes raw modrm sib
      displacement gprs segBases =
    movMemoryAddressedSpec abi site addr mmu cap extract32 addseg code32 prefixes raw modrm sib
      displacement gprs segBases) :=
  ⟨movMemoryRoute, movMemoryAddressed_matches⟩

end IA64.IA32Logic
