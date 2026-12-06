/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

structure CacheDescriptor where
  unified : BitVec 1
  memory_attribute : Byte
  associativity : Byte
  line_shift : Byte
  stride_shift : Byte
  store_latency : Byte
  load_latency : Byte
  store_hints : Byte
  load_hints : Byte
  size : BitVec 32
  alias_boundary : Byte
  tag_lsb : Byte
  tag_msb : Byte

-- SDM Vol. 2, pp. 2:374–375, Figs. 11-2 and 11-3.
-- The figures mark padding as reserved. This checks QEMU's zero-filled
-- output. The separate reserved return register is explicitly zero in the SDM.
def cacheConfig1 (d : CacheDescriptor) : Word :=
  d.load_hints ++ d.store_hints ++ d.load_latency ++ d.store_latency ++
    d.stride_shift ++ d.line_shift ++ d.associativity ++ (0 : BitVec 5) ++
    d.memory_attribute.truncate 2 ++ d.unified

def cacheConfig2 (d : CacheDescriptor) : Word :=
  (0 : Byte) ++ d.tag_msb ++ d.tag_lsb ++ d.alias_boundary ++ d.size

def cacheInfoRequest (splitL2 : Bool) (level kind : Nat) : Prop :=
  (kind = 1 ∧ (level = 0 ∨ (level = 1 ∧ splitL2 = true))) ∨
  (kind = 2 ∧ level < 3)

local instance (splitL2 : Bool) (level kind : Nat) :
    Decidable (cacheInfoRequest splitL2 level kind) := by
  unfold cacheInfoRequest
  infer_instance

def cacheInfoResult (regs : RegisterFile) (splitL2 : Bool) (d : CacheDescriptor) :
    RegisterFile :=
  if regs 31 = 0 ∧ cacheInfoRequest splitL2 (regs 29).toNat (regs 30).toNat then
    fun reg => if reg = 8 then 0 else if reg = 9 then cacheConfig1 d
      else if reg = 10 then cacheConfig2 d else if reg = 11 then 0 else regs reg
  else palStatusWords regs (-2)

end FunctionSpec

namespace FunctionImplementation
open FunctionSpec

def cCacheConfig1 (d : CacheDescriptor) : Word := @CONFIG1@
def cCacheConfig2 (d : CacheDescriptor) : Word := @CONFIG2@

private theorem cacheConfig1_matches (d : CacheDescriptor) (attr : d.memory_attribute ≤ 1) :
    cCacheConfig1 d = cacheConfig1 d := by
  rcases d with ⟨u, a, ways, line, stride, sl, ll, sh, lh, size, alias, lo, hi⟩
  simp only at attr
  unfold cCacheConfig1 cacheConfig1
  bv_decide

private theorem cacheConfig2_matches (d : CacheDescriptor) :
    cCacheConfig2 d = cacheConfig2 d := by
  rcases d with ⟨u, a, ways, line, stride, sl, ll, sh, lh, size, alias, lo, hi⟩
  unfold cCacheConfig2 cacheConfig2
  bv_decide

private theorem cacheRequest_matches (merced splitL2 : Bool) (level kind : Nat)
    (consistent : merced = true → splitL2 = false) :
    cCacheExists merced splitL2 level kind = true ↔ cacheInfoRequest splitL2 level kind := by
  cases merced <;> cases splitL2 <;> simp at consistent
  all_goals
    by_cases z : level = 0 <;> by_cases o : level = 1 <;>
      simp [cCacheExists, cacheInfoRequest, z, o, Bool.and_eq_true, beq_iff_eq] <;> omega

-- The pinned model selector assigns these three fields in its Merced
-- data-cache branch, the two L1 branches, and the successful L2/L3 branches.
def cCacheAccessFields (merced : Bool) (kind : Nat) : Byte × Byte × Byte :=
  (if kind = 1 then @NO_STORE_LATENCY@ else @STORE_LATENCY@,
   if merced && kind == 2 then @STORE_HINTS@ else 0,
   if merced && kind == 2 then @LOAD_HINTS@ else 0)

-- SDM Vol. 2, p. 2:375, store-latency encoding 0xff and Tables 11-68/69.
theorem cacheInfoAccessFields (merced : Bool) (kind : Nat) :
    let (latency, store, load) := cCacheAccessFields merced kind
    store &&& 0xf6 = 0 ∧ load &&& 0xf4 = 0 ∧
    (kind = 1 → latency = 0xff ∧ store = 0) := by
  by_cases instr : kind = 1
  · subst kind
    cases merced <;> decide
  · by_cases data : kind = 2
    · subst kind
      cases merced <;> decide
    · cases merced <;> simp [cCacheAccessFields, instr, data]

def cCacheInfo (regs : RegisterFile) (merced splitL2 : Bool) (d : CacheDescriptor) :
    RegisterFile :=
  if regs 31 ≠ 0 ∨ cCacheExists merced splitL2 (regs 29).toNat (regs 30).toNat = false then
    cReturnStatus regs (-2)
  else fun reg =>
    if reg = 8 then 0 else if reg = 9 then cCacheConfig1 d else if reg = 10 then cCacheConfig2 d
    else if reg = 11 then 0 else regs reg

theorem cacheInfoPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (merced splitL2 : Bool) (d : CacheDescriptor) (selector : s.gr 28 = 2)
    (_mode : staticCallMode 2 s.psr) (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) (consistent : merced = true → splitL2 = false)
    (attr : d.memory_attribute ≤ 1) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s (cCacheInfo s.gr merced splitL2 d) =
        queryReturn s (cacheInfoResult s.gr splitL2 d) := by
  refine ⟨mappedPortal s entry identity tlb perm mapped, ?_, ?_, portalZeroFlags.1,
    portalZeroFlags.2, normalReturnNoTrap s.psr psr, ?_⟩
  · rw [selector]
    decide
  · rw [selector]
    decide
  · rw [queryService_matches _ _ psr aligned]
    congr 1
    unfold cCacheInfo cacheInfoResult
    have equivalent := cacheRequest_matches merced splitL2 (s.gr 29).toNat (s.gr 30).toNat consistent
    cases accepted : cCacheExists merced splitL2 (s.gr 29).toNat (s.gr 30).toNat <;>
      by_cases reserved : s.gr 31 = 0
    · have rejected : ¬ cacheInfoRequest splitL2 (s.gr 29).toNat (s.gr 30).toNat := by
        simpa [accepted] using equivalent
      simp [accepted, reserved, rejected, returnStatus_matches]
    · rw [if_pos (Or.inl reserved), if_neg (fun h => reserved h.1)]
      exact returnStatus_matches _ _
    · have valid := equivalent.mp accepted
      simp [accepted, reserved, valid, cacheConfig1_matches d attr, cacheConfig2_matches d]
    · rw [if_pos (Or.inl reserved), if_neg (fun h => reserved h.1)]
      exact returnStatus_matches _ _

-- Distinct nonzero bytes exercise both word layouts. Out-of-range high bits
-- and a nonzero reserved argument must fail without contributing a descriptor.
theorem cacheInfoRegisterWitnesses :
    let d : CacheDescriptor := ⟨1, 1, 4, 5, 6, 7, 8, 9, 11, 0x12345678, 12, 13, 14⟩
    let args : Word → Word → Word → RegisterFile :=
      fun level kind reserved reg =>
        if reg = 28 then 2 else if reg = 29 then level else if reg = 30 then kind
        else if reg = 31 then reserved else 42
    let ok := cCacheInfo (args 0 2 0) false false d
    ok 8 = 0 ∧ ok 9 = 0x0b09080706050403 ∧ ok 10 = 0x000e0d0c12345678 ∧ ok 11 = 0 ∧
    cCacheInfo (args 0x100000000 2 0) false false d 8 = -2 ∧
    cCacheInfo (args 0 0x100000002 0) false false d 8 = -2 ∧
    cCacheInfo (args 0 2 1) false false d 8 = -2 ∧
    cCacheInfo (args 1 1 0) false false d 8 = -2 ∧
    cCacheInfo (args 1 1 0) false true d 8 = 0 := by
  decide

theorem cacheInfoPortalWitness :
    ∃ (s : PortalState) (d : CacheDescriptor),
      s.gr 28 = 2 ∧ staticCallMode 2 s.psr ∧ staticCallPsr s.psr ∧ s.b0 &&& 15 = 0 ∧
      mapsPortal s 0x1000 none none 0 ∧ d.memory_attribute ≤ 1 ∧
      cMatchesEntry s.psr s.ip 0x1000 none none 0 = true ∧
      (cStaticService s (cCacheInfo s.gr false false d)).gr 8 = 0 ∧
      (cStaticService s (cCacheInfo s.gr false false d)).gr 10 = 0x000e0d0c12345678 ∧
      (cStaticService s (cCacheInfo s.gr false false d)).ip = 0x2000 := by
  let regs : RegisterFile := fun reg => if reg = 28 ∨ reg = 30 then 2 else 0
  let s : PortalState := ⟨regs, 0, 0x2000, 0x100000000000, 0x1000, 0⟩
  let d : CacheDescriptor := ⟨1, 1, 4, 5, 6, 7, 8, 9, 11, 0x12345678, 12, 13, 14⟩
  have mode := physicalModeAdmissible 2
  refine ⟨s, d, by decide, mode.1, mode.2, by decide, ?_, by decide, by decide,
    by decide, by decide, by decide⟩
  unfold mapsPortal
  decide

end FunctionImplementation
