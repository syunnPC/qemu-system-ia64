# SPDX-License-Identifier: GPL-2.0-or-later
"""Extract the IA-32 scalar memory preflight and alignment branches."""

import re

import check as bridge


def projections(sources, body, require_same):
    exceptions = "target/ia64/ia32/excp_helper.c"
    x86 = sources["target/i386/cpu.h"]
    ia64 = sources["target/ia64/cpu.h"]
    for name in ("AC_MASK", "CR0_AM_MASK", "EXCP11_ALGN"):
        yield bridge.macro(x86, name)
    yield bridge.macro(ia64, "IA64_PSR_AC")
    require_same(body(sources, exceptions, "ia64_ia32_check_block_alignment"),
                 "ia32_check_block_alignment(xenv, addr, size, true, retaddr);",
                 "scalar EFLAGS.AC permission")
    preflight = body(sources, exceptions, "ia64_ia32_check_segment_access")
    bridge.get_match(r"if \(invalid\) \{\s*ia32_raise_fault\([^;]+;\s*}\s*"
                     r"mmu_access\s*=\s*access & IA64_IA32_SEG_ACCESS_WRITE \? MMU_DATA_STORE : MMU_DATA_LOAD;\s*"
                     r"mmu_idx = cpu_mmu_index\(env_cpu\(env\), false\);\s*"
                     r"ia64_ia32_probe_access\(env, linear, size, mmu_access, mmu_idx, retaddr\);\s*"
                     r"ia64_ia32_check_block_alignment\(xenv, linear, size, retaddr\);\s*$",
                     preflight, "segment faults, memory probe, alignment order")
    check = body(sources, exceptions, "ia32_check_block_alignment")
    guard, align_switch, fault = bridge.get_match(
        r"^\s*CPUIA64State \*env = \(CPUIA64State \*\)xenv;\s*"
        r"(bool psr_ac = .*?)\s*(switch \(size\) \{.*?\})\s*"
        r"if \((addr & \(alignment - 1\))\) \{\s*env->cr_ifa = addr;\s*"
        r"ia32_raise_fault\(xenv, EXCP11_ALGN, 0, retaddr\);\s*}\s*$",
        check, "alignment preflight exit"
    ).groups()
    guard = guard.replace("env->psr", "psr").replace("xenv->cr[IA32_CR0_INDEX]", "cr0")
    guard = guard.replace("xenv->hflags", "hflags").replace("cpu_compute_eflags(xenv)", "raw_flags")
    guard = guard.replace("!allow_eflags_ac", "false").replace("return;", "return 0;")
    # Cases with non-scalar widths belong to other instruction families.
    scalar, default = bridge.get_match(
        r"switch \(size\) \{\s*case 2:\s*case 4:\s*case 8:\s*"
        r"([^}]+?break;)\s*case 10:.*?default:\s*(return;)\s*}", align_switch,
        "scalar size selection"
    ).groups()
    alignment = bridge.expression(scalar, "alignment")
    if default != "return;":
        raise ValueError("Unexpected operation for a scalar byte")
    yield f"""
uint32_t cScalarAlignment(uint64_t psr, uint32_t raw_flags, uint64_t cr0,
                          uint32_t hflags, uint64_t addr, uint8_t size) {{
    {guard}
    if (size == 2 || size == 4) {{ alignment = {alignment}; }} else return 0;
    return ({fault}) ? EXCP11_ALGN : 0;
}}
"""


def segment_projections(sources, body):
    x86 = sources["target/i386/cpu.h"]
    for stem in ("B", "P", "S", "DPL"):
        yield bridge.macro(x86, f"DESC_{stem}_SHIFT")
    for stem in ("B", "P", "S", "DPL", "CS", "R", "W", "E", "A"):
        yield bridge.macro(x86, f"DESC_{stem}_MASK")
    for name in ("VM_MASK", "CR0_PE_MASK", "EXCP0C_STACK", "EXCP0D_GPF"):
        yield bridge.macro(x86, name)
    for name, source in (
        *(("R_" + name, x86) for name in ("CS", "SS", "GS")),
        *(("IA64_IA32_SEG_ACCESS_" + name, sources["target/ia64/ia32/ia32.h"]) for name in ("READ", "WRITE")),
    ):
        yield f"#define {name} " + bridge.get_match(rf"\b{name}\s*=\s*(\d+),", source, name)[1]
    preflight = body(sources, "target/ia64/ia32/excp_helper.c", "ia64_ia32_check_segment_access")
    declarations, initial, selector, checks, vector = bridge.get_match(
        r"^\s*CPUIA64State \*env = \(CPUIA64State \*\)xenv;\s*"
        r"SegmentCache \*cache;\s*uint32_t eflags = cpu_compute_eflags\(xenv\);\s*"
        r"uint32_t offset;\s*uint32_t last;\s*(uint32_t upper;.*?)\s*"
        r"MMUAccessType mmu_access;\s*int mmu_idx;\s*"
        r"(if \(size == 0\) \{\s*return;\s*\})\s*"
        r"ia64_ia32_record_data_access\(env, linear, size, access\);\s*"
        r"(if \(seg > R_GS\) \{\s*return;\s*\})\s*"
        r"cache = &xenv->segs\[seg\];\s*"
        r"offset = \(uint32_t\)linear - \(uint32_t\)cache->base;\s*"
        r"last = offset \+ size - 1;\s*(dpl = .*?)\s*"
        r"if \(invalid\) \{\s*ia32_raise_fault\(xenv, ([^,]+), 0,\s*retaddr\);\s*\}",
        preflight, "scalar segmentation boundaries"
    ).groups()
    declarations = (declarations.replace("uint32_t upper;", "").replace("xenv->hflags", "hflags")
                    .replace("xenv->cr[IA32_CR0_INDEX]", "cr0"))
    checks = checks.replace("cache->flags", "descriptor").replace("cache->limit", "limit")
    comparisons = (
        ("offset <= limit", "within_lower"),
        ("offset > limit", "!within_lower"),
        ("offset > upper", "!offset_within_upper"),
        ("last < offset", "wrap"),
        ("last >= offset", "!wrap"),
        ("last > upper", "!last_within_upper"),
        ("last > limit", "!last_within_limit"),
        ("limit != UINT32_MAX", "!full_limit"),
    )
    for comparison, argument in comparisons:
        if checks.count(comparison) != 1:
            raise ValueError(f"Expected one segment comparison: {comparison}")
        checks = checks.replace(comparison, argument)
    upper_assignment = bridge.get_match(r"upper = ([^;]+);", checks, "expand-down segment upper bound")
    yield f"uint32_t cSegmentUpper(uint32_t descriptor) {{ return {upper_assignment[1]}; }}"
    checks = checks.replace(upper_assignment[0], "")
    if re.search(r"\b(offset|last|upper|limit)\b", checks):
        raise ValueError(f"Unbound segment comparison: {checks}")
    # C promotes bool to int for |= and converts the resulting integer back to bool.
    checks = re.sub(r"invalid \|= ([^;]+);", r"invalid = ((uint32_t)invalid | (\1)) != 0;", checks)
    yield f"""
uint32_t cSegmentVector(uint32_t eflags, uint64_t cr0, uint32_t hflags, uint32_t descriptor,
                        uint8_t seg, uint8_t size, uint8_t access, bool within_lower,
                        bool offset_within_upper, bool wrap, bool last_within_upper,
                        bool last_within_limit, bool full_limit) {{
    {declarations}
    {initial.replace("return;", "return 0;")}
    {selector.replace("return;", "return 0;")}
    {checks}
    return invalid ? ({vector}) : 0;
}}
"""


def lock_projections(sources, body):
    x86 = sources["target/i386/tcg/decode-new.c.inc"]
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    bridge.get_match(r"X86_GEN_SEGMENT_ACCESS_CHECK\(s, s->A0, s->mem_seg,\s*size, access\);\s*}"
                     r"\s*if \(s->prefix & PREFIX_LOCK\) \{\s*X86_GEN_LOCK_INTERCEPT_CHECK\(s, s->A0, size\);",
                     x86, "locked operand preflight before lock intercept")
    bridge.get_match(r"gen_helper_ia32_lock_check\(tcg_env, \(addr\), tcg_constant_i32\(size\)\)",
                     bridge.macro(adapter, r"X86_GEN_LOCK_INTERCEPT_CHECK\(s, addr, size\)"),
                     "lock interception helper")
    yield bridge.macro(sources["target/ia64/cpu.h"], "IA64_DCR_LC")
    kind = "IA64_IA32_INTERCEPT_LOCK"
    yield f"#define {kind} " + bridge.get_match(
        rf"\b{kind}\s*=\s*(\d+),", sources["target/ia64/ia32/ia32.h"], kind
    )[1]
    helper = body(sources, "target/ia64/ia32/excp_helper.c", "helper_ia32_lock_check")
    expression, fault = bridge.get_match(
        r"^\s*CPUX86State \*xenv = &env->ia32;\s*(uint32_t addr = linear;.*?)"
        r"env->cr_ifa = addr;\s*ia32_raise_fault\(xenv, (\w+), 0, GETPC\(\)\);\s*}\s*"
        r"env->cr_ifa = addr;\s*ia64_ia32_raise_intercept\(xenv, IA64_IA32_INTERCEPT_LOCK, 0, GETPC\(\)\);\s*$",
        helper, "lock-check fault and exception exits"
    ).groups()
    expression = expression.replace("env->cr_dcr", "dcr").replace("env->psr", "psr")
    expression = expression.replace("cpu_compute_eflags(xenv)", "eflags")
    expression = expression.replace("xenv->cr[IA32_CR0_INDEX]", "cr0").replace("xenv->hflags", "hflags")
    probe = r"ia64_exec_probe_writeback\(env, addr, size, MMU_DATA_STORE, GETPC\(\)\)"
    bridge.get_match(probe, expression, "lock preflight writeback probe")
    expression = re.sub(probe, "writeback_probe", expression)
    expression = expression.replace("return;", "return 0;")
    yield f"""
uint32_t cLockOutcome(uint64_t dcr, uint64_t psr, uint32_t eflags, uint64_t cr0,
                      uint32_t hflags, uint64_t linear, uint8_t size, bool writeback_probe) {{
    {expression}
        return {fault};
    }}
    return 256 | {kind};
}}
"""


def access_projections(sources, body):
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    x86 = "target/i386/tcg/translate.c"
    decoder = sources["target/i386/tcg/decode-new.c.inc"]
    loop = bridge.get_match(
        r"\bunsigned access = 0;\s*unsigned size = 0;\s*unsigned i;\s*gen_lea_modrm\(s, &decode\);"
        r"(.*?)\s*if \(decode.e.gen != gen_BOUND",
        decoder, "translated operand direction and size"
    )[1]
    bridge.get_match(r"gen_helper_ia32_segment_access\(\s*tcg_env, \(addr\), tcg_constant_i32\(seg\),"
                     r"\s*tcg_constant_i32\(size\), tcg_constant_i32\(access\)\);",
                     bridge.macro(adapter, r"X86_GEN_SEGMENT_ACCESS_CHECK\(s, addr, seg, size, access\)"),
                     "segment preflight helper arguments")
    for name in ("X86_SEG_ACCESS_READ", "X86_SEG_ACCESS_WRITE"):
        yield bridge.macro(sources[x86], name)
    mask = bridge.get_match(r"\bMO_SIZE\s*=\s*(0x[\da-f]+),",
                            sources["include/exec/memop.h"], "effective memory operation size mask")[1]
    yield f"#define MO_SIZE {mask}"
    yield "#define MAX(a, b) ((a) > (b) ? (a) : (b))"
    check_store_and_load = (
        ("gen_op_ld_v", "READ", "ld"), ("gen_op_st_v", "WRITE", "st"),
    )
    for function, direction, op in check_store_and_load:
        bridge.get_match(
            rf"if \(s->mem_seg >= 0\) \{{\s*X86_GEN_SEGMENT_ACCESS_CHECK\(s, a0, s->mem_seg,"
            rf"\s*1 << \(idx & MO_SIZE\),\s*X86_SEG_ACCESS_{direction}\);\s*}}\s*"
            rf"tcg_gen_qemu_{op}_tl\(t0, a0, s->mem_index,\s*idx \| MO_LE \| X86_MEMOP_ALIGNMENT\(s, idx\)\);",
            body(sources, x86, function), f"scalar {direction.lower()} check before little-endian operation"
        )
    loop = loop.replace("decode.op[i].has_ea", "((memory >> i) & 1)")
    loop = loop.replace("decode.op[i].ot", "width").replace("s->prefix & PREFIX_LOCK", "locked")
    yield f"""
uint32_t cMemoryPlan(uint8_t memory, uint8_t width, bool locked) {{
    unsigned access = 0, size = 0, i;
    {loop}
    return (size << 8) | access;
}}
"""
