# SPDX-License-Identifier: GPL-2.0-or-later
"""Source projections for register and TCG helper operations."""

from pathlib import Path
import re

from Decode.check import expression, get_match, uncomment
from Functions.source import (
    CPU, FP, INTERNALS, MMU, RSE, SYSTEM, TCG_HELPERS, check_definition, expand,
)

HERE = Path(__file__).resolve().parent

def register_model(sources, values):
    def check(path, name, result, sig, body):
        check_definition(sources[path], name, result, sig, body)

    check(RSE, "ia64_rse_pgr_nat_get", "bool", "const CPUIA64State *env, uint32_t p",
          "return (env->rse.rse_pgr_nat[p / 64] >> (p % 64)) & 1;")
    check(CPU, "ia64_rse_mark_gr_dirty", "void", "CPUIA64State *env, uint32_t reg", """
        if (reg >= IA64_STACKED_GR_BASE && reg < IA64_GR_COUNT) {
            uint32_t bit = reg - IA64_STACKED_GR_BASE;
            env->rse.rse_gr_dirty[bit / 64] |= 1ULL << (bit % 64);
        }
        """)
    check(FP, "ia64_fpsr_sf_shift", "uint32_t", "uint32_t sf",
          "return IA64_FPSR_SF0_SHIFT + (sf & 3) * IA64_FPSR_SF_BITS;")
    check(FP, "ia64_fpsr_sf_controls", "uint64_t", "const CPUIA64State *env, uint32_t sf",
          "return (env->ar_fpsr >> ia64_fpsr_sf_shift(sf)) & IA64_FPSR_SF_CONTROLS_MASK;")
    check(FP, "ia64_fpsr_sf_flags", "uint64_t", "const CPUIA64State *env, uint32_t sf",
          "return (env->ar_fpsr >> (ia64_fpsr_sf_shift(sf) + IA64_FPSR_SF_FLAGS_SHIFT)) &"
          "IA64_FPSR_SF_FLAGS_MASK;")
    check(FP, "ia64_fpcvt_signed_magnitude", "uint32_t", "uint32_t value",
          "return (value & (UINT32_C(1) << 31)) ? -value : value;")
    check(SYSTEM, "ia64_reserved_rsc_field", "bool", "uint64_t value",
          "return value & ~(0x1fULL | (0x3fffULL << IA64_RSC_LOADRS_SHIFT));")
    check(SYSTEM, "ia64_reserved_pfs_field", "bool", "uint64_t value",
          "return (value & (0xfULL << 58)) || (value & (0x3fffULL << 38));")
    check(MMU, "ia64_debug_plm_match", "bool", "uint64_t control, uint8_t access_level",
          "return control & (1ULL << (56 + (access_level & 3)));")
    check(MMU, "ia64_debug_address_match", "bool", "uint64_t reference, uint64_t address, uint64_t mask",
          "return (reference & mask) == (address & mask);")
    for declaration in (r"uint64_t rse_pgr_nat\[2\];", r"uint64_t rse_gr_dirty\[2\];"):
        get_match(declaration, sources[INTERNALS], declaration)
    get_match(r"^#define ar_fpsr\s+ar\[IA64_AR_FPSR\]", sources[CPU], "FPSR register")
    get_match(r"IA64_AR_FPSR = 40,", sources[CPU], "FPSR index")
    lift = (HERE / "RegisterLift.lean.inc").read_text(encoding="utf-8")
    return re.sub(r"@([^@]+)@", lambda match: expression(expand(match[1], values), {}), lift)


SYSTEM_HELPER = "target/ia64/helper/helper-system.c"


def register_access(root, sources, values):
    helper_h = (root / TCG_HELPERS).read_text(encoding="utf-8")
    helper_c = uncomment((root / SYSTEM_HELPER).read_text(encoding="utf-8"))
    cpu = sources[CPU]
    system = sources[SYSTEM]
    for name, extent in (("dahr", "8"), ("rr", "IA64_RR_COUNT"), ("msr", "IA64_MSR_COUNT"),
                         ("dbr", "IA64_DBR_COUNT"), ("ibr", "IA64_IBR_COUNT"), ("pkr", "IA64_PKR_COUNT")):
        get_match(rf"uint64_t {name}\[{extent}\];", cpu, f"{name} backing file")
    for name, expected in (("IA64_RR_COUNT", 8), ("IA64_DBR_COUNT", 16),
                           ("IA64_IBR_COUNT", 16), ("IA64_DBR_IMPLEMENTED_COUNT", 8),
                           ("IA64_IBR_IMPLEMENTED_COUNT", 8), ("IA64_MSR_COUNT", 1024), ("IA64_PKR_COUNT", 16)):
        if int(values[name].strip(), 0) != expected:
            raise ValueError(f"{name} no longer has the bound used by register access proofs")


    check_definition(system, "ia64_system_reset_dahr", "void", "CPUIA64State *env",
                     "memset(env->dahr, 0, sizeof(env->dahr));")
    check_definition(cpu, "ia64_env_cpu_class", r"IA64CPUClass\s*\*", "CPUIA64State *env",
                     "return container_of(env_cpu(env)->cc, IA64CPUClass, parent_class);")
    for member in ("cpuid_version", "cpuid_features"):
        get_match(rf"uint64_t {member};", cpu, f"CPUID profile {member}")
    operations = [
        ("read_cpuid", "cpuidRead", 64, False, """
            IA64CPUClass *icc = ia64_env_cpu_class(env);
            index &= 0xff;
            switch (index) {
            case 0: return IA64_CPUID_VENDOR0;
            case 1: return IA64_CPUID_VENDOR1;
            case 2: return IA64_CPUID_SERIAL;
            case 3: return icc->cpuid_version;
            case 4: return icc->cpuid_features;
            default: return 0;
            }
            """),
        ("mov_pkrgr_read", "pkrRead", 32, False,
         "if (pkr_num < IA64_PKR_COUNT) { return env->pkr[pkr_num]; } return 0;"),
        ("mov_pkrgr_indexed_read", "pkrIndexedRead", 64, False,
         "pkr_num &= 0xff; if (pkr_num < IA64_PKR_COUNT) { return env->pkr[pkr_num]; } return 0;"),
        ("read_dahr_indexed", "dahrRead", 64, False,
         "return env->dahr[index & 7] & 0x7ff;"),
        ("write_dahr", "dahrWrite", 32, True,
         "env->dahr[index & 7] = value & 0x7ff;"),
        ("read_msr", "msrRead", 64, False,
         "if (index < IA64_MSR_COUNT) { return env->msr[index]; } return 0;"),
        ("write_msr", "msrWrite", 64, True,
         "if (index < IA64_MSR_COUNT) { env->msr[index] = value; }"),
        ("mov_rrgr_read", "rrRead", 64, False,
         "uint32_t rr_num = (rr_addr >> 61) & 7;"
         "if (rr_num < 8) { return env->rr[rr_num]; } return 0;"),
    ]
    for family, mask in (("dbr", 3), ("ibr", 7)):
        limit = f"IA64_{family.upper()}_IMPLEMENTED_COUNT"
        operations.extend([
            (f"read_{family}", f"{family}Read", 32, False,
             f"index &= 0xff; if (index >= {limit}) {{ return 0; }} return env->{family}[index];"),
            (f"write_{family}", f"{family}Write", 32, True,
             f"index &= 0xff; if (index < {limit}) {{"
             f"if (index & 1) {{ value &= ~({mask}ULL << 60); }} env->{family}[index] = value; }}"),
        ])
    declarations = []
    for helper, op, width, write, body in operations:
        reg = {"mov_rrgr_read": "rr_addr", "mov_pkrgr_read": "pkr_num",
               "mov_pkrgr_indexed_read": "pkr_num"}.get(helper, "index")
        sig = f"CPUIA64State *env, uint{width}_t {reg}"
        args = f"env, {reg}"
        implementation = f"ia64_system_{helper}"
        if write:
            sig += ", uint64_t value"
            args += ", value"
            result, prefix = "void", ""
            abi = f"DEF_HELPER_3({helper}, void, env, i{width}, i64)"
        else:
            result, prefix = "uint64_t", "return "
            abi = f"DEF_HELPER_FLAGS_2({helper}, TCG_CALL_NO_RWG_SE, i64, env, i{width})"
        check_definition(system, implementation, result, sig, body)
        check_definition(helper_c, f"helper_{helper}", result, sig,
                         f"{prefix}{implementation}({args});")
        get_match(rf"^{re.escape(abi)}$", helper_h, f"TCG ABI for {helper}")
        model = "c" + op[0].upper() + op[1:]
        declarations.append(f"def cHelper_{helper} := {model}")
    lift = (HERE / "AccessLift.lean.inc").read_text(encoding="utf-8")
    return re.sub(r"@([^@]+)@", lambda match: expression(expand(match[1], values), {}), lift) + (
        "\n" + "\n".join(declarations) + "\n"
    )
