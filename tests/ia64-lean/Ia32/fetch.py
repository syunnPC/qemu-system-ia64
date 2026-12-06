# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the IA-32 instruction-breakpoint and code-fetch checks."""

import re

import check as bridge


def projections(sources, body, require_same):
    exceptions = "target/ia64/ia32/excp_helper.c"
    x86 = sources["target/i386/cpu.h"]
    ia64 = sources["target/ia64/cpu.h"]
    for name in ("VIF_MASK", "VIP_MASK", "CR4_VME_MASK", "CR4_PVI_MASK", "DESC_TYPE_SHIFT"):
        yield bridge.macro(x86, name)
    yield bridge.macro(ia64, "IA64_PSR_DB")
    source = body(sources, exceptions, "ia64_ia32_code_fetch_valid")
    code = bridge.get_match(
        r"^\s*SegmentCache \*cs = &xenv->segs\[R_CS\];\s*"
        r"uint32_t eflags = cpu_compute_eflags\(xenv\);\s*"
        r"uint32_t eip = linear - \(uint32_t\)cs->base;\s*uint32_t last = eip \+ size - 1;\s*"
        r"(unsigned type = .*?return true;)\s*$",
        source, "code fetch integrity conditions"
    )[1]
    for actual, projected in (
        ("cs->flags", "desc"), ("xenv->hflags", "hflags"), ("xenv->cr[IA32_CR0_INDEX]", "cr0"),
        ("xenv->cr[IA32_CR4_INDEX]", "cr4"),
        ("eip > cs->limit", "!within"),
        ("(last >= eip ? last > cs->limit : cs->limit != UINT32_MAX)", "!span"),
    ):
        if actual not in code:
            raise ValueError(f"Missing fetch projection {actual}")
        code = code.replace(actual, projected)
    yield f"""
bool cFetchAllowed(uint32_t desc, uint32_t flags, uint32_t hflags, uint64_t cr0, uint64_t cr4,
                   bool within, bool span) {{
    uint32_t eflags = flags;
    {code}
}}
"""
    check = body(sources, exceptions, "ia64_ia32_check_fetch_fault_priority")
    tests = bridge.get_match(
        r"^\s*CPUX86State \*xenv = &env->ia32;\s*uint32_t eflags = cpu_compute_eflags\(xenv\);\s*"
        r"(if .*)\Z", check, "code fetch fault order"
    )[1]
    tests = tests.replace("env->psr", "psr").replace("ia32_instruction_breakpoint_match(env, linear)", "match")
    tests = tests.replace("ia64_ia32_code_fetch_valid(xenv, linear, 1)", "allowed")
    for exception in ("EXCP01_DB", "EXCP0D_GPF"):
        tests = tests.replace(f"ia32_raise_fault(xenv, {exception}, 0, retaddr);", f"return {exception};")
    yield f"""
uint32_t cFetchFault(uint64_t psr, uint32_t eflags, bool match, bool allowed) {{
    {tests}
    return 0;
}}
"""
    cpl = body(sources, "target/ia64/cpu.h", "ia64_psr_cpl")
    yield f"uint8_t ia64_psr_cpl(uint64_t psr) {{ {cpl} }}"
    source = body(sources, exceptions, "ia32_instruction_breakpoint_match")
    predicate = bridge.get_match(
        r"unsigned cpl = ia64_psr_cpl\(env->psr\);\s*unsigned pair;\s*"
        r"for \(pair = 0; pair < 4; pair\+\+\) \{\s*"
        r"uint64_t address = env->ibr\[pair \* 2\];\s*uint64_t control = env->ibr\[pair \* 2 \+ 1\];\s*"
        r"if \((.*?)\) \{\s*return true;\s*}\s*}\s*return false;",
        source, "one of four IA-32 code breakpoint pairs"
    )[1]
    for name in ("ia32_debug_plm_match", "ia32_debug_address_match"):
        params, function = bridge.c_function(sources[exceptions], name)
        yield f"bool {name}({params}) {{ {function} }}"
    terms = bridge.get_match(
        r"(.*?)\s*&&\s*ia32_debug_address_match\(ip, address, \(uint32_t\)control\)\Z",
        predicate, "breakpoint address mask in the decoded predicate"
    )[1]
    yield f"""
bool cFetchBreakEnabled(uint64_t psr, uint64_t address, uint64_t control) {{
    unsigned cpl = ia64_psr_cpl(psr);
    return {terms};
}}
bool cFetchBreakLow(uint64_t address, uint64_t control, uint32_t ip) {{
    return ia32_debug_address_match(ip, address, (uint32_t)control);
}}
"""
    bridge.get_match(
        r"if \(!probe && is_ifetch && \(cpu->env.psr & IA64_PSR_IS\) &&\s*"
        r"\(uint32_t\)addr == ia64_ia32_virtual_ip\(&cpu->env\)\) \{\s*"
        r"ia64_ia32_check_fetch_fault_priority\(&cpu->env, addr, 0\);\s*}\s*rid =",
        body(sources, "target/ia64/cpu.c", "ia64_cpu_tlb_fill"), "IA-32 first-page checks before IA-64 lookup"
    )
    require_same(body(sources, exceptions, "helper_ia32_code_fetch_check"),
                 "env->ia32_data_breakpoints = 0; ia64_ia32_check_fetch_fault_priority(env, env->ip, GETPC());",
                 "IA-32 fetch completion accumulator reset")


def page_projections(sources, body):
    source = body(sources, "target/ia64/ia32/excp_helper.c",
                  "ia64_ia32_code_fetch_fault_probes_second_page")
    rule = bridge.get_match(
        r"return (size && .*?) &&\s*ia64_ia32_code_fetch_valid\(xenv, insn, 1\) &&\s*"
        r"ia64_ia32_code_fetch_valid\(xenv, linear, first_page_size\);\s*\Z",
        source, "second-page probe only after first-byte and first-page integrity checks"
    )[1]
    last = bridge.expression(source, "uint32_t last")
    boundary = bridge.expression(source, "uint32_t boundary")
    for field, expression in (
        ("uint32_t insn_eip", "insn - (uint32_t)cs->base"),
        ("uint32_t boundary_eip", "boundary - (uint32_t)cs->base"),
        ("unsigned first_page_size", "boundary - linear"),
    ):
        bridge.get_match(re.escape(expression),
                         bridge.expression(source, field), field, full=True)
    params = sources["target/ia64/cpu-param.h"]
    page_bits = bridge.macro(params, "TARGET_PAGE_BITS")
    yield page_bits
    page = sources["include/exec/target_page.h"]
    bridge.get_match(r"#\s*define TARGET_PAGE_SIZE\s+\(1 << TARGET_PAGE_BITS\)", page, "constant page size")
    bridge.get_match(r"#\s*define TARGET_PAGE_MASK\s+\(\(TARGET_PAGE_TYPE\)-1 << TARGET_PAGE_BITS\)",
                     page, "constant page mask")
    yield "#define TARGET_PAGE_SIZE (1u << TARGET_PAGE_BITS)"
    yield "#define TARGET_PAGE_MASK (UINT32_MAX << TARGET_PAGE_BITS)"
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    bridge.get_match(r"ia64_ia32_code_fetch_fault_probes_second_page\(\s*"
                     r"\(env\), \(uint32_t\)\(insn\), \(uint32_t\)\(pc\), \(size\)\)",
                     bridge.macro(adapter, r"X86_CODE_FETCH_FAULT_PROBES_SECOND_PAGE\(env, insn, pc, size\)"),
                     "IA-32 second-page probe from shared decoder")
    advance = body(sources, "target/i386/tcg/decode-new.c.inc", "advance_pc")
    bridge.get_match(
        r"if \(unlikely\(!X86_CODE_FETCH_VALID\(env, pc, num_bytes\)\)\) \{\s*"
        r"if \(X86_CODE_FETCH_FAULT_PROBES_SECOND_PAGE\(\s*env, s->base.pc_next, pc, num_bytes\)\)"
        r" \{\s*uint64_t page2 = \(pc & TARGET_PAGE_MASK\) \+ TARGET_PAGE_SIZE;\s*"
        r"\(void\)translator_ldub\(X86_TRANSLATOR_ENV\(env\), &s->base, page2\);\s*}\s*"
        r"s->pc \+= num_bytes;\s*siglongjmp\(s->jmpbuf, 1\);",
        advance, "second TLB probe before invalid code-fetch exit"
    )
    cross = bridge.get_match(r"^size && \(\(linear \^ last\) & TARGET_PAGE_MASK\)", rule,
                             "fetch crosses a virtual page")[0]
    gate = rule.replace(cross, "crosses").replace("cs->limit", "limit")
    gate = gate.replace("boundary_eip >= insn_eip", "within").replace("limit > boundary_eip", "beyond")
    yield f"""
bool cFetchCrossesPage(uint32_t linear, uint8_t size) {{
    uint32_t last = {last};
    return {cross};
}}
uint32_t cFetchSecondPage(uint32_t linear) {{ return {boundary}; }}
bool cSecondPageProbeGate(bool crosses, bool within, bool beyond, bool first_valid, bool span_valid) {{
    return {gate} && first_valid && span_valid;
}}
"""
