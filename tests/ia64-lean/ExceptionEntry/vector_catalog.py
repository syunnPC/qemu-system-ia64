# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the QEMU exception IDs and ordinary vector table to the SDM catalog."""

from pathlib import Path
import re


HERE = Path(__file__).resolve().parent
# One representative SDM priority for each implementation ID; IDs with
# several architectural causes are further classified by ISR at delivery.
PRIORITIES = {
    "BREAK": 37, "ILLEGAL": 35, "RESERVED_TEMPLATE": 35, "VHPT_FAULT": 23,
    "ITLB_FAULT": 24, "DTLB_FAULT": 54, "ALT_ITLB": 22, "ALT_DTLB": 52,
    "DATA_NESTED_TLB": 51, "DATA_ACCESS": 59, "GENERAL": 35,
    "NAT_CONSUMPTION": 43, "EXTINT": 5, "UNALIGNED": 63,
    "PAGE_NOT_PRESENT": 55, "INST_ACCESS": 29, "DATA_DIRTY": 60,
    "INST_ACCESS_BIT": 30, "DATA_ACCESS_BIT": 61, "INST_KEY_MISS": 27,
    "DATA_KEY_MISS": 57, "KEY_PERMISSION": 58, "UNIMPL_DATA_ADDR": 45,
    "UNIMPL_INST_ADDR": 19, "PRIVILEGED_OP": 38, "PRIVILEGED_REG": 46,
    "RESERVED_REG_FIELD": 44, "FP_FAULT": 71, "FP_TRAP": 73,
    "DISABLED_ISA_TRANSITION": 40, "DISABLED_FP": 39,
    "UNSUPPORTED_DATA_REFERENCE": 70, "VIRTUALIZATION": 48,
    "IA32_EXCEPTION": 20, "IA32_INTERCEPT": 33, "IA32_INTERRUPT": 81,
    "TAKEN_BRANCH": 75, "SINGLE_STEP": 76, "DEBUG": 62, "LOWER_PRIVILEGE": 74,
}


def generate_catalog(header, exception):
    enum = re.search(r"typedef enum IA64Exception\s*\{(.*?)\}\s*IA64Exception;",
                     header, re.S)
    table = re.search(r"const uint16_t ia64_ivt_vectors\[IA64_EXCP_MAX\]\s*=\s*\{(.*?)\};",
                      exception, re.S)
    if enum is None or table is None:
        raise ValueError("Missing IA-64 interruption enum or vector table")
    entries = [item.strip() for item in enum[1].split(",") if item.strip()]
    ids = {}
    for entry in entries[:-1]:
        match = re.fullmatch(r"IA64_EXCP_(\w+)\s*=\s*(\d+)", entry)
        if match is None or match[1] in ids:
            raise ValueError(f"Unexpected exception ID {entry}")
        ids[match[1]] = int(match[2])
    limit = len(ids)
    if entries[-1] != "IA64_EXCP_MAX" or ids.get("NONE") != 0 or set(ids.values()) != set(range(limit)):
        raise ValueError("Unexpected exception ID range")
    vectors = {}
    for entry in (item.strip() for item in table[1].split(",") if item.strip()):
        match = re.fullmatch(r"\[IA64_EXCP_(\w+)\]\s*=\s*(0x[\da-fA-F]+|\d+)", entry)
        if match is None or match[1] in vectors:
            raise ValueError(f"Unexpected vector entry {entry}")
        vectors[match[1]] = int(match[2], 0)
    if ids.keys() != vectors.keys() or ids.keys() - {"NONE"} != PRIORITIES.keys():
        raise ValueError("Exception vector IDs and independent catalog binding differ")
    if not re.search(r"if\s*\(excp >= IA64_EXCP_MAX \|\| excp == IA64_EXCP_NONE\)\s*\{"
                     r"\s*return;\s*\}", exception):
        raise ValueError("Native interruption delivery guard changed")
    base_mask = re.search(
        r"cpu->env\.ip\s*=\s*\(cpu->env\.cr_iva\s*&\s*~(0x[\da-f]+)ULL\)\s*\|\s*vector;",
        exception)
    if base_mask is None:
        raise ValueError("Native vector address calculation changed")
    iva_mask = int(base_mask[1], 16)
    order = sorted(ids, key=ids.get)
    source_entries = ", ".join(str(vectors[name]) for name in order)
    declared_offsets = ", ".join(map(str, sorted({vectors[name] for name in PRIORITIES})))
    priority_entries = ", ".join(str(PRIORITIES.get(name, 0)) for name in order)
    return (HERE / "VectorCatalog.lean.inc").read_text() + f"""
namespace IA64ExceptionEntry

def sourceRawVector (id : Nat) : Option Nat :=
  (#[{source_entries}] : Array Nat)[id]?

def sourceVector (id : Nat) : Option Nat :=
  if id == 0 || decide ({limit} ≤ id) then none else sourceRawVector id

def sourcePriority (id : Nat) : Nat :=
  (#[{priority_entries}] : Array Nat)[id]?.getD 0

def sourceVectorAddress (iva offset : BitVec 64) : BitVec 64 :=
  (iva &&& ~~~{iva_mask}) ||| offset

theorem vectorAddressUsesRelocatedIVA (iva offset : BitVec 64) (inTable : offset < 0x8000) :
    sourceVectorAddress iva offset = ((iva >>> 15) <<< 15) + offset := by
  unfold sourceVectorAddress
  bv_decide

theorem vectorTableMatchesSDM (id : Fin {limit}) :
    sourceVector id.val = architectedOffset (sourcePriority id.val) := by
  decide +revert

theorem noExceptionHasNoVector :
    sourceRawVector 0 = some 0 ∧ sourceVector 0 = none := by decide

theorem unknownExceptionHasNoVector (id : Nat) (outside : {limit} ≤ id) :
    sourceVector id = none := by
  simp [sourceVector, outside]

theorem implementedVectorsExcludeReserved (id : Fin {limit}) :
    (match sourceVector id.val with
    | none => id.val == 0
    | some offset => [SlotUse.native, .ia32].contains (sdmSlotUse offset)) = true := by
  decide +revert

theorem unboundNativeVectorStarts (slot : Fin 128) :
    let offset := slot.val * 0x100
    sdmSlotUse offset = .native →
      ([{declared_offsets}] : List Nat).contains offset = false →
      offset = 0x3400 ∨ offset = 0x5700 := by
  decide +revert

end IA64ExceptionEntry
"""
