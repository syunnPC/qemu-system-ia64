/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

open IA64GenericTail (Abi Ref)
open IA64HelperEmitters (Host)
open TcgMemory.ScalarPublication (Options Op)

inductive MemoryMovePublished where
  | instruction (op : MemoryMoveOp)
  | guest (address : Ref) (op : Op)
  deriving DecidableEq

private def memoryWidthCode (width : BitVec 2) : TcgMemory.Width :=
  if width = 0 then .w1 else if width = 1 then .w2 else if width = 2 then .w4 else .w8

private def publishMemory (lower : Bool → TcgMemory.Width → Options → List Op)
    (o : Options) : MemoryMoveOp → List MemoryMovePublished
  | .loadT0LeUnaligned addr mmu width =>
    (lower true (memoryWidthCode width) {o with guestBig := false, mmu := BitVec.ofNat 5 mmu}).map
      (.guest addr)
  | .storeT0LeUnaligned addr mmu width =>
    (lower false (memoryWidthCode width) {o with guestBig := false, mmu := BitVec.ofNat 5 mmu}).map
      (.guest addr)
  | op => [.instruction op]

private def sourceMemory (load : Bool) (width : TcgMemory.Width) (o : Options) : List Op :=
  if load then TcgMemory.ScalarPublication.qemuLd width o else TcgMemory.ScalarPublication.qemuSt width o

private theorem sourceMemory_matches (load : Bool) (width : TcgMemory.Width) (o : Options) :
    sourceMemory load width o = TcgMemory.ScalarPublication.scalarPlan load width o := by
  obtain ⟨read, write⟩ := TcgMemory.ScalarPublication.genericPublication width o
  cases load <;> simp only [sourceMemory, if_true, Bool.false_eq_true, if_false, read, write]

def cMovMemoryPublication (host : Host) (abi : Abi) (site : Nat) (addr : Ref)
    (seg : BitVec 32) (mmu : BitVec 5) (cap : Options) (extract32 code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm : BitVec 8) : Option (List MemoryMovePublished) :=
  (cMovMemorySequence host abi site addr seg mmu.toNat extract32 code32 prefixes raw modrm).map
    (fun ops => ops.flatMap (publishMemory sourceMemory cap))

def expectedMovMemoryPublication (abi : Abi) (site : Nat) (addr : Ref)
    (seg : BitVec 32) (mmu : BitVec 5) (cap : Options) (extract32 code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm : BitVec 8) : Option (List MemoryMovePublished) :=
  (expectedMovMemorySequence abi site addr seg mmu.toNat extract32 code32 prefixes raw modrm).map
    (fun ops => ops.flatMap (publishMemory TcgMemory.ScalarPublication.scalarPlan cap))

theorem movMemoryPublication_matches (host : Host) (abi : Abi) (site : Nat) (addr : Ref)
    (seg : BitVec 32) (mmu : BitVec 5) (cap : Options) (extract32 code32 : Bool)
    (prefixes : List (BitVec 8)) (raw modrm : BitVec 8)
    (legal : flagLegacyPrefixes prefixes) (sizeFits : prefixes.length + 7 ≤ 15) :
    cMovMemoryPublication host abi site addr seg mmu cap extract32 code32 prefixes raw modrm =
      expectedMovMemoryPublication abi site addr seg mmu cap extract32 code32 prefixes raw modrm := by
  have lower := funext fun load => funext fun width => funext (sourceMemory_matches load width)
  simp only [cMovMemoryPublication, expectedMovMemoryPublication,
    movMemorySequence_matches _ _ _ _ _ _ _ _ _ _ _ legal sizeFits, lower]

theorem movMemoryRoute :
  (∀ (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (site : Nat) (addr : IA64GenericTail.Ref)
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
      expectedMovMemoryPublication abi site addr seg mmu cap extract32 code32 prefixes raw modrm) :=
  ⟨movMemorySequence_matches, movMemoryPublication_matches⟩

end IA64.IA32Logic
