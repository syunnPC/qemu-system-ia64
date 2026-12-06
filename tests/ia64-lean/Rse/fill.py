# SPDX-License-Identifier: GPL-2.0-or-later
"""Project the final mandatory payload load of a restored register frame."""

import hashlib

from Decode.check import get_match, uncomment
from Rse.frames import function, require


# The projection below specializes each helper to the clean RAM path.
# Pin whole bodies to exclude extra assignments outside that path.
BODIES = {
    "ia64_rse_complete_frame_loads": "e70b67cdc4fcdb442351502dcd185253a85f1d9533970e74c82421a2d4672899",
    "ia64_rse_load_one": "c766b6e658a09b017c5d2450eef18981d5741324ac3ed2a9dc2cfdae5b8eae3b",
    "ia64_rse_fill_collection": "d9a4789eb033bd7c9a2482fb6895c79c042b8a06621f521b3ecc12bb5056b3a3",
    "ia64_rse_read_u64": "91a1d42bf361bacc285002420d5e71ba962b983ac6a68598fcb719fa204c5578",
    "ia64_rse_load_rnat_stash": "3c382d13c41465611f0846f2c83948d1ab6c536fb11b8bd8bcd2123801fdf681",
    "ia64_rse_rnat_shadow_overlay": "a456de59af1089aea5f3a07b7a8791877993f43f475e48682cca806f675a88ee",
    "ia64_rse_rnat_shadow_clip": "0aae43b0f1edd820b9baa202b0ebbb24341789fd30af98637c7c187dac5f2c79",
    "ia64_rse_pgr_nat_set": "d5b3323444a97b5c80ab5f900cd857e3c33ec35f33981fa613d7e612192b7057",
    "ia64_rse_pgr_nat_get": "eb31eeb533bc0a9eb270f3e5c06e2783f708214cd37c239b35a897645cfa05ca",
    "ia64_gr_nat_set": "e1e0829feea4065863bc3463bac4cb869b9f28801bd619480f11ac78039ccbe1",
    "ia64_rse_rnat_move_bspstore": "a2fce13888705a458162d755e8ef57a9596ec83ecc2bc5b577c50c1aff051da1",
}


def fill_updates(root, source, header):
    for name, digest in BODIES.items():
        if hashlib.sha256(function(source, name).encode()).hexdigest() != digest:
            raise ValueError(f"mandatory fill projection changed in {name}")
    endian = get_match(r"#define IA64_RSC_BE\s+(0x[\da-fA-F]+)ULL",
                       header, "RSC endian mask")[1]
    base = get_match(r"#define IA64_STACKED_GR_BASE\s+(\d+)",
                     header, "stacked register base")[1]
    access = uncomment((root / "target/ia64/exec-access.c").read_text(encoding="utf-8"))
    require(function(access, "ia64_exec_load_mmuidx"), """
        case 8:
            return big_endian ? cpu_ldq_be_mmuidx_ra(env, addr, mmu_idx, ra)
                              : cpu_ldq_le_mmuidx_ra(env, addr, mmu_idx, ra);
    """, "fill RAM load uses RSC-endian doublewords")
    require(function(source, "ia64_rse_return_to_frame"), """
        ia64_rse_sync_frame_in(env);
        ia64_rse_invalidate_stacked_alat(env);
        ia64_rse_complete_frame_loads(env, 0);
    """, "normal branch-return completion")
    require(function(source, "ia64_rse_resume_incomplete_frame"),
            "ia64_rse_complete_frame_loads(env, 0);", "normal RFI completion")
    return f"""
def fillReadC (i : FillInput) (addr : Word) : Word :=
  spillRamWord (i.ram addr) (decide (i.rsc &&& {endian} ≠ 0))

def fillAddressC (s : FillState) : Word :=
  let live := s.clean + s.cleanNat + s.dirty + s.dirtyNat
  s.bsp - BitVec.ofInt 64 ((live + 1) * 8)

def fillPhysicalC (s : FillState) : U32 :=
  BitVec.ofInt 32 (wrapPhysC ((s.bol.toNat : Int) - (s.clean + s.dirty + 1)))

def fillCollectionC (i : FillInput) (s : FillState) (addr : Word) : RnatBits :=
  let c := collectWordC addr
  let fromRam := if s.bspstore > c then
    (fillReadC i c &&& fullRnatMaskC, fullRnatMaskC) else (0, 0)
  let (value, defined) := match s.load with
    | some (owner, latched) =>
      if owner = c then
        (latched.value &&& (latched.defined &&& fullRnatMaskC),
          latched.defined &&& fullRnatMaskC)
      else fromRam
    | none => fromRam
  ⟨value &&& defined &&& fullRnatMaskC, defined⟩

def fillUpdateC (i : FillInput) (s : FillState) : FillState :=
  let addr := fillAddressC s
  let p := fillPhysicalC s
  let v := physToVirtC s.sof s.sor s.rrb s.bol p
  let reg := {base} + v
  let rnat := fillCollectionC i s addr
  let value := fillReadC i addr
  let nat := (rnat.value >>> (collectBitC addr).zeroExtend 64) &&& 1 != 0
  let physical := fillStore s.physical p (value, nat)
  let stacked := if v < s.sof.zeroExtend 32 ∧ reg ≠ 0
    then fillStore s.stacked (reg - 32) (physical p)
    else s.stacked
  {{ s with
    dirty := s.dirty + 1
    clean := s.clean + 1 - 1
    invalid := s.invalid - 1
    bspstore := s.bspstore - 8
    cfle := false
    physical := physical
    stacked := stacked
    load := some (collectWordC addr, rnat) }}

def completeFinalPayloadC (i : FillInput) (s : FillState) : Option FillState :=
  if 0 ≤ s.dirty ∧ 0 ≤ s.dirtyNat then some s
  else if collectBitC (fillAddressC s) = 63 then none
  else if s.dirty + 1 < 0 ∨ s.dirtyNat < 0 then none
  else some (fillUpdateC i s)

def fillLoadCollectionC (i : FillInput) (s : FillState) : FillState :=
  let addr := fillAddressC s
  {{ s with
    dirtyNat := s.dirtyNat + 1
    cleanNat := s.cleanNat + 1 - 1
    bspstore := s.bspstore - 8
    cfle := true
    load := some (collectWordC addr, ⟨fillReadC i addr &&& fullRnatMaskC, fullRnatMaskC⟩) }}

def completeCollectionAndPayloadC (i : FillInput) (s : FillState) : Option FillState :=
  if collectBitC (fillAddressC s) = 63 then
    completeFinalPayloadC i (fillLoadCollectionC i s)
  else none
"""
