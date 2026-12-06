
/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64Mmu

-- Intel Itanium SDM 2.3 Vol. 2, Tables 4-11 and 4-12 and §4.4.7–10.
inductive AttributeAccess where
  | load | store | fetch

def virtualDataAttributeDefined (a : BitVec 3) : Bool :=
  match a.toNat with
  | 0 | 4 | 5 | 6 | 7 => true
  | _ => false

-- NaTPage may defer a control-speculative load as a NaT result.
def permitsControlSpeculation (a : BitVec 3) : Bool :=
  match a.toNat with
  | 0 | 6 | 7 => true
  | _ => false

-- The extra Store→Load barrier is this implementation's response to the
-- stricter UC/UCE class. This predicate describes local TLB flag selection.
def localStoreLoadFence (a : BitVec 3) (access : AttributeAccess) : Bool :=
  match a.toNat, access with
  | 4, .load | 5, .load => true
  | _, _ => false

-- This platform profile omits the optional exported UCE fetchadd.
def supportsBaselineSemaphore (a : BitVec 3) : Bool := a == 0

-- Physical addressing uses WBL (represented by 0) and UC (represented by 4).
-- The Boolean records limited speculation rather than non-speculation.
def physicalDataAttribute (a : BitVec 64) : BitVec 3 × Bool :=
  if a < 0x8000000000000000#64 then (0, true) else (4, false)

end IA64Mmu
