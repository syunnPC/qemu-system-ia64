/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

open IA64GenericTail (Abi Operation Ref)
open IA64HelperEmitters (Host Declaration)

private def memoryMoveForm (raw modrm : BitVec 8) (code32 override locked : Bool) : BitVec 16 :=
  let width : BitVec 2 := if raw.getLsbD 0 then if code32 != override then 2 else 1 else 0
  if raw.extractLsb' 2 6 = 40 then
    0#8 ++ (if locked then 1#1 else 0#1) ++ (if raw.getLsbD 1 then 0#1 else 1#1) ++ 1#1 ++ width ++ 0#3
  else if raw.extractLsb' 2 6 = 34 ∧ modrm.extractLsb' 6 2 ≠ 3 then
    0#8 ++ (if locked then 1#1 else 0#1) ++ (if raw.getLsbD 1 then 1#1 else 0#1) ++
      1#1 ++ width ++ modrm.extractLsb' 3 3
  else 0

theorem movMemoryForm_matches (raw modrm : BitVec 8) (code32 override locked : Bool) :
    cMovMemForm raw modrm (if code32 then 1 else 0) (if override then 1 else 0)
      (if locked then 1 else 0) = memoryMoveForm raw modrm code32 override locked := by
  dsimp only [cMovMemForm, memoryMoveForm]
  bv_decide

private def segmentDeclaration : Declaration :=
  ⟨"ia32_segment_access", .noResult, [.env, .targetLong, .i32, .i32, .i32], 0⟩

private theorem segmentWrapper_matches (host : Host) :
    IA64HelperEmitters.compiled_ia32_segment_access host =
      IA64HelperEmitters.expected segmentDeclaration := by
  cases host <;> decide

private def cSegmentCall (host : Host) (abi : Abi) (site : Nat) (addr : Ref)
    (seg size access : BitVec 32) : List Operation :=
  let header := IA64HelperEmitters.compiled_ia32_segment_access host
  let handles := [Ref.env, addr, .i32 seg, .i32 size, .i32 access]
  let bind := fun item : IA64HelperEmitters.Operand =>
    IA64GenericTail.Operand.mk item.conversion (handles[item.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (header.result.map bind).toList
    (header.inputs.map bind) header.metadata

private def segmentCallSpec (abi : Abi) (site : Nat) (addr : Ref)
    (seg size access : BitVec 32) : List Operation :=
  IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, addr⟩, ⟨.i32, .i32 seg⟩,
    ⟨.i32, .i32 size⟩, ⟨.i32, .i32 access⟩] (IA64HelperEmitters.expectedMetadata segmentDeclaration)

private theorem segmentCall_matches (host : Host) (abi : Abi) (site : Nat) (addr : Ref)
    (seg size access : BitVec 32) : cSegmentCall host abi site addr seg size access =
      segmentCallSpec abi site addr seg size access := by
  simp only [cSegmentCall, segmentCallSpec, segmentWrapper_matches, IA64GenericTail.callPublication]
  rfl

inductive MemoryMoveOp where
  | check (call : Operation)
  | loadT0LeUnaligned (addr : Ref) (mmu : Nat) (width : BitVec 2)
  | storeT0LeUnaligned (addr : Ref) (mmu : Nat) (width : BitVec 2)
  | loadGpr (src : BitVec 3) (shift : Nat)
  | writeGpr (op : MovImmediateOp)
  deriving DecidableEq

private def memoryRead (form : BitVec 16) : Bool := form.getLsbD 6

private def selectMemory (form : BitVec 16) : BitVec 3 :=
  if memoryRead form then 2 else 1

private def memoryWidth (form : BitVec 16) : BitVec 2 :=
  form.extractLsb' 3 2

private def formatSize (width : BitVec 2) : BitVec 32 :=
  1#32 <<< width.zeroExtend 32

private def cMoveMem (check : Nat → BitVec 32 → BitVec 32 → List Operation) (site : Nat)
    (addr : Ref) (segment : BitVec 32) (mmu : Nat) (extract32 : Bool) (form : BitVec 16) :
    Option (List MemoryMoveOp) :=
  let width := memoryWidth form
  let reg := form.extractLsb' 0 3
  let mem := selectMemory form
  let access := cMemoryPlan mem width 0
  let read := memoryRead form
  let checks : List MemoryMoveOp := (check site ((access.extractLsb' 8 8).zeroExtend 32)
    ((access.extractLsb' 0 2).zeroExtend 32)).map .check
  let accessKind : BitVec 32 := if read then 1 else 2
  let preflight : List MemoryMoveOp := if !segment.getLsbD 31 then
    (check (site + 1) (formatSize width) accessKind).map .check else []
  if form.getLsbD 5 && !form.getLsbD 7 then
    if read then some (checks ++ preflight ++ [.loadT0LeUnaligned addr mmu width,
      .writeGpr (cMovWrite extract32 width reg)])
    else some (checks ++ [.loadGpr ((cRegisterIndex width reg).setWidth 3)
      (if width == 0 && reg.getLsbD 2 then 8 else 0)] ++ preflight ++ [.storeT0LeUnaligned addr mmu width])
  else none

private def memoryMoveSpec (check : Nat → BitVec 32 → BitVec 32 → List Operation) (site : Nat)
    (addr : Ref) (segment : BitVec 32) (mmu : Nat) (extract32 : Bool) (form : BitVec 16) :
    Option (List MemoryMoveOp) :=
  let width := memoryWidth form
  let reg := form.extractLsb' 0 3
  let read := memoryRead form
  let size := formatSize width
  let selector : BitVec 32 := if read then 1 else 2
  let early : List MemoryMoveOp := (check site size selector).map .check
  let adjacent : List MemoryMoveOp := if !segment.getLsbD 31 then (check (site + 1) size selector).map .check else []
  if form.getLsbD 5 && !form.getLsbD 7 then
    if read then some (early ++ adjacent ++ [.loadT0LeUnaligned addr mmu width,
      .writeGpr (expectedWrite extract32 width reg)])
    else some (early ++ [.loadGpr (registerIndex width reg) (if highByte width reg then 8 else 0)] ++
      adjacent ++ [.storeT0LeUnaligned addr mmu width])
  else none

private theorem sizeMatches (width : BitVec 2) (read : Bool) :
    let plan := cMemoryPlan (if read then 2 else 1) width 0
    (plan.extractLsb' 8 8).zeroExtend 32 = formatSize width ∧
      (plan.extractLsb' 0 2).zeroExtend 32 = if read then 1 else 2 := by
  let mem : BitVec 3 := if read then 2 else 1
  change ((cMemoryPlan mem width 0).extractLsb' 8 8).zeroExtend 32 = formatSize width ∧
    ((cMemoryPlan mem width 0).extractLsb' 0 2).zeroExtend 32 = if read then 1 else 2
  have plan : cMemoryPlan mem width 0 = memoryPlan mem width false :=
    memoryPlan_matches mem width false
  rw [plan]
  dsimp only [memoryPlan, formatSize, mem]
  constructor <;> bv_decide

private theorem memoryPublication (check : Nat → BitVec 32 → BitVec 32 → List Operation)
    (site : Nat) (addr : Ref) (segment : BitVec 32) (mmu : Nat) (extract32 : Bool) (form : BitVec 16) :
    cMoveMem check site addr segment mmu extract32 form =
      memoryMoveSpec check site addr segment mmu extract32 form := by
  have h := sizeMatches (memoryWidth form) (memoryRead form)
  simp only [cMoveMem, memoryMoveSpec, selectMemory, h.1, h.2, registerIndex_matches,
    highByte, write_matches]

def cMovMemorySequence (host : Host) (abi : Abi) (site : Nat) (addr : Ref)
    (seg : BitVec 32) (mmu : Nat) (extract32 code32 : Bool) (prefixes : List (BitVec 8))
    (raw modrm : BitVec 8) : Option (List MemoryMoveOp) :=
  let scan := processPrefixes cPrefixStep prefixes 0
  cMoveMem (fun slot size access => cSegmentCall host abi slot addr seg size access) site addr seg
    mmu extract32 (cMovMemForm raw modrm (if code32 then 1 else 0)
      (if scan.getLsbD 3 then 1 else 0) (if scan.getLsbD 2 then 1 else 0))

def expectedMovMemorySequence (abi : Abi) (site : Nat) (addr : Ref)
    (seg : BitVec 32) (mmu : Nat) (extract32 code32 : Bool) (prefixes : List (BitVec 8))
    (raw modrm : BitVec 8) : Option (List MemoryMoveOp) :=
  memoryMoveSpec (fun slot size access => segmentCallSpec abi slot addr seg size access) site addr seg
    mmu extract32 (memoryMoveForm raw modrm code32 (prefixes.contains 0x66) false)

theorem movMemorySequence_matches (host : Host) (abi : Abi) (site : Nat) (addr : Ref) (seg : BitVec 32)
    (mmu : Nat) (extract32 code32 : Bool) (prefixes : List (BitVec 8)) (raw modrm : BitVec 8)
    (legal : flagLegacyPrefixes prefixes) (_sizeFits : prefixes.length + 7 ≤ 15) :
    cMovMemorySequence host abi site addr seg mmu extract32 code32 prefixes raw modrm =
      expectedMovMemorySequence abi site addr seg mmu extract32 code32 prefixes raw modrm := by
  have lock : (processPrefixes cPrefixStep prefixes 0).getLsbD 2 = false :=
    (prefixSequenceKeepsLock prefixes (0#32) legal.1).trans rfl
  have width : (processPrefixes prefixStep prefixes 0).getLsbD 3 = prefixes.contains 0x66 :=
    (scanOperandOverride prefixes (0#32) legal.1).trans rfl
  unfold cMovMemorySequence expectedMovMemorySequence
  simp only [lock, if_false]
  rw [processPrefixes_matches, width, movMemoryForm_matches, memoryPublication]
  simp only [segmentCall_matches]

end IA64.IA32Logic
