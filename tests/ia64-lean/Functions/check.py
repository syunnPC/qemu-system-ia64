#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check complete IA-64 functions against their reference contracts."""

import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Decode.check import ROOT, expression, get_match, run_lean, uncomment
from Rse.check import frame

from Functions.native_registers import native_registers
from Functions.pal import pal_model, pal_portal, stacked_pal_model
from Functions.pal_queries import generate as pal_queries
from Functions.pal_model_numbers import generate as pal_model_numbers
from Functions.pal_operational_queries import generate as pal_operational_queries
from Functions.registers import register_access, register_model
from Functions.simd import simd_model
from Functions.source import (
    CPU, FP, FPREG, INTERNALS, MMU, PAL, RSE, SYSTEM,
    check_definition, compact, expand, function, macros,
)


FIELDS = (
    (CPU, "ia64_sapic_lid", "uint64_t", "uint8_t id, uint8_t eid"),
    (CPU, "ia64_rr_rid", "uint32_t", "uint64_t rr"),
    (CPU, "ia64_physical_address", "uint64_t", "uint64_t addr"),
    (CPU, "ia64_ip_bundle_addr", "uint64_t", "uint64_t ip"),
    (CPU, "ia64_psr_cpl", "uint8_t", "uint64_t psr"),
    (CPU, "ia64_rsc_pl", "uint8_t", "uint64_t rsc"),
    (CPU, "ia64_pte_ma", "uint8_t", "uint64_t pte"),
    (CPU, "ia64_rr_index", "uint8_t", "uint64_t va"),
    (MMU, "ia64_pte_ar", "uint8_t", "uint64_t pte"),
    (MMU, "ia64_pte_pl", "uint8_t", "uint64_t pte"),
)

WIDTHS = {"uint8_t": 8, "uint32_t": 32, "uint64_t": 64}


def field(source, values, name, result, signature):
    (term,) = get_match(r"\s*return\s+([^;]+);\s*", function(source, name, result, signature),
                       name, full=True).groups()
    arguments = [entry.split() for entry in signature.split(", ")]
    names = {arg: (arg if typ == "uint64_t" else f"({arg}.zeroExtend 64)")
             for typ, arg in arguments}
    value = expression(expand(term, values), names)
    if result != "uint64_t":
        value = f"{value}.truncate {WIDTHS[result]}"
    binders = " ".join(f"({arg} : BitVec {WIDTHS[typ]})" for typ, arg in arguments)
    return f"def c_{name} {binders} : BitVec {WIDTHS[result]} := {value}\n"


def structured(sources, values):
    def check(path, name, result, sig, body):
        check_definition(sources[path], name, result, sig, body)

    check(CPU, "ia64_external_interrupt_vector_valid", "bool", "uint8_t vector",
          "return vector == 0 || vector == 2 || vector >= 16;")
    check(CPU, "ia64_cfm_frame_fields_valid", "bool", "uint32_t sof, uint32_t sol, uint32_t sor",
          "return sof <= IA64_STACKED_GR_COUNT && sol <= sof && (sor << 3) <= sof;")
    check(MMU, "ia64_page_size_from_shift", "uint64_t", "uint64_t ps_bits",
          "if (ps_bits < 12) { ps_bits = 12; } return 1ULL << ps_bits;")
    check(MMU, "ia64_itir_page_size", "uint64_t", "CPUIA64State *env",
          "uint64_t ps_bits = (env->cr_itir >> IA64_ITIR_PS_SHIFT) & IA64_ITIR_PS_MASK;"
          "return ia64_page_size_from_shift(ps_bits);")
    check(MMU, "ia64_gr_page_size", "uint64_t", "uint64_t value",
          "return ia64_page_size_from_shift((value >> IA64_ITIR_PS_SHIFT) & IA64_ITIR_PS_MASK);")
    check(RSE, "ia64_rse_current_pfs", "uint64_t", "const CPUIA64State *env",
          "return ia64_rse_current_cfm(env) | ((env->ar_ec & 0x3fULL) << IA64_PFS_PEC_SHIFT)"
          " | ((uint64_t)ia64_psr_cpl(env->psr) << IA64_PFS_PPL_SHIFT);")
    check(CPU, "ia64_tlb_entry_present", "bool", "const IA64TlbEntry *entry",
          "return entry->pte & IA64_PTE_PRESENT;")
    check(MMU, "ia64_pte_perm", "uint8_t", "uint64_t pte, uint8_t access_level",
          "if (!(pte & IA64_PTE_PRESENT)) { return 0; }"
          "return ia64_tlb_effective_perm(ia64_pte_ar(pte), ia64_pte_pl(pte), access_level);")
    check(CPU, "ia64_tlb_effective_perm", "uint8_t", "uint8_t ar, uint8_t pl, uint8_t access_level",
          """
          if (access_level > 3 || pl > 3) { return 0; }
          switch (ar & 7) {
          case 0: return access_level <= pl ? IA64_TLB_R : 0;
          case 1: return access_level <= pl ? (IA64_TLB_R | IA64_TLB_X) : 0;
          case 2: return access_level <= pl ? (IA64_TLB_R | IA64_TLB_W) : 0;
          case 3: return access_level <= pl ? IA64_TLB_ALL : 0;
          case 4: if (access_level > pl) { return 0; }
                  return access_level == 0 || access_level < pl
                      ? (IA64_TLB_R | IA64_TLB_W) : IA64_TLB_R;
          case 5: if (access_level > pl) { return 0; }
                  return access_level == 0 ? IA64_TLB_ALL : (IA64_TLB_R | IA64_TLB_X);
          case 6: if (access_level > pl) { return 0; }
                  return access_level != 0 && access_level == pl
                      ? IA64_TLB_ALL : (IA64_TLB_R | IA64_TLB_W);
          case 7: return access_level == 0 ? (IA64_TLB_R | IA64_TLB_X) : IA64_TLB_X;
          default: return 0;
          }
          """)

    check(MMU, "ia64_probe_access_level", "uint8_t", "CPUIA64State *env, uint64_t access_level",
          "uint8_t requested_pl = access_level & 3; uint8_t current_cpl = ia64_psr_cpl(env->psr);"
          "return requested_pl < current_cpl ? current_cpl : requested_pl;")
    check(CPU, "ia64_tlb_match", "bool", "const IA64TlbEntry *entry, uint64_t va, uint32_t rid",
          "if (!entry->valid || entry->ps == 0 || entry->rid != rid) { return false; }"
          "return ((va ^ entry->va) & entry->page_mask) == 0;")
    check(CPU, "ia64_va_vpn_mask", "uint64_t", "uint64_t ps",
          "return IA64_REGION7_PHYS_MASK & ~(ps - 1);")
    check(CPU, "ia64_va_page_base", "uint64_t", "uint64_t va, uint64_t ps",
          "return va & ia64_va_vpn_mask(ps);")
    check(FPREG, "ia64_fpreg_tag_bit", "uint64_t", "unsigned reg",
          "return 1ULL << (reg % 64);")
    check(FPREG, "ia64_fpreg_is_nat", "bool", "const CPUIA64State *env, unsigned reg",
          "return reg > 1 && reg < IA64_FR_COUNT && ((env->fp.fr_nat[reg / 64] >> (reg % 64)) & 1);")
    check(FPREG, "ia64_fpreg_is_integer", "bool", "const CPUIA64State *env, unsigned reg",
          "return reg > 1 && reg < IA64_FR_COUNT && ((env->fp.fr_sig[reg / 64] >> (reg % 64)) & 1);")
    check(FPREG, "ia64_fpreg_mark_written", "void", "CPUIA64State *env, unsigned reg",
          """
          if (reg <= 1) { return; }
          env->psr |= reg >= 32 ? IA64_PSR_MFH : IA64_PSR_MFL;
          if (reg >= 32) { env->fp.rotating_fr_live = true; }
          """)
    for declaration in (r"uint64_t psr;", r"uint64_t cr\[IA64_CR_COUNT\];",
                        r"uint64_t ar\[IA64_AR_COUNT\];", r"uint64_t pte;",
                        r"^#define ar_ec\s+ar\[IA64_AR_EC\]",
                        r"^#define cr_itir\s+cr\[IA64_CR_ITIR\]",
                        r"IA64_CR_ITIR = 21,", r"IA64_AR_EC = 66,"):
        get_match(declaration, sources[CPU], declaration)
    tlb_members = get_match(r"typedef struct IA64TlbEntry\s*\{(.*?)\} IA64TlbEntry;",
                            sources[CPU], "TLB entry members")[1]
    for typ, member in (("uint64_t", "va"), ("uint64_t", "ps"), ("uint64_t", "page_mask"),
                        ("uint64_t", "pte"), ("uint32_t", "rid"), ("uint8_t", "valid")):
        get_match(rf"\b{typ}\s+{member};", tlb_members, member)
    for declaration in (r"uint64_t fr_nat\[2\];", r"uint64_t fr_sig\[2\];",
                        r"bool rotating_fr_live;"):
        get_match(declaration, sources[INTERNALS], declaration)
    if re.fullmatch(r"\(128\)", compact(expand("IA64_FR_COUNT", values))) is None:
        raise ValueError("FP metadata bounds have changed")
    if compact(expand("IA64_ITIR_PS_MASK", values)) != "(0x3f)":
        raise ValueError("page-size shift no longer known to fit 6 bits")

    lift = (HERE / "Lift.lean.inc").read_text(encoding="utf-8")
    return re.sub(r"@([^@]+)@", lambda match: expression(expand(match[1], values), {}), lift)


def frame_bytes(source, header):
    narrow = "(sof sol : BitVec 7) (sor : BitVec 4) (rrb_gr rrb_fr : BitVec 7)\n    (rrb_pr : BitVec 6)"
    full = "(sof sol sor rrb_gr rrb_fr rrb_pr : BitVec 8)"
    lifted = frame(source, header)
    if lifted.count(narrow) != 1:
        raise ValueError("unexpected frame marker lift")
    return lifted.replace(narrow, full)


def generate(root):
    sources = {name: uncomment((root / name).read_text(encoding="utf-8"))
               for name in (CPU, MMU, RSE, FPREG, INTERNALS, PAL, FP, SYSTEM)}
    values = macros(sources[CPU]) | macros(sources[MMU]) | macros(sources[FP]) | macros(sources[SYSTEM])
    return "".join([
        (HERE / "Spec.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AccessSpec.lean.inc").read_text(encoding="utf-8"),
        (HERE / "RegisterSpec.lean.inc").read_text(encoding="utf-8"),
        (HERE / "SimdSpec.lean.inc").read_text(encoding="utf-8"),
        (HERE / "PalSpec.lean.inc").read_text(encoding="utf-8"),
        "\nnamespace FunctionImplementation\nopen FunctionSpec\n",
        *(field(sources[path], values, name, result, sig)
          for path, name, result, sig in FIELDS),
        frame_bytes(sources[RSE], sources[CPU]),
        structured(sources, values),
        (HERE / "Proofs.lean.inc").read_text(encoding="utf-8"),
        register_access(root, sources, values),
        (HERE / "AccessProofs.lean.inc").read_text(encoding="utf-8"),
        register_model(sources, values),
        (HERE / "RegisterProofs.lean.inc").read_text(encoding="utf-8"),
        simd_model(root),
        (HERE / "SimdProofs.lean.inc").read_text(encoding="utf-8"),
        pal_model(sources),
        (HERE / "PalProofs.lean.inc").read_text(encoding="utf-8"),
        "\nend FunctionImplementation\n",
        pal_portal(root, values),
        pal_queries(root, values),
        pal_model_numbers(root),
        pal_operational_queries(root),
        stacked_pal_model(sources),
        native_registers(root),
    ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    try:
        source = generate(args.source_root)
        if args.emit_lean:
            args.emit_lean.write_text(source, encoding="utf-8")
        else:
            with tempfile.TemporaryDirectory(prefix="ia64-functions-") as temp:
                path = Path(temp) / "Implementation.lean"
                path.write_text(source, encoding="utf-8")
                run_lean(Path(temp), path)
            print("PASS IA-64 function, helper ABI, and static PAL continuation contracts")
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"IA-64 function check failed: {error}\n")


if __name__ == "__main__":
    main()
