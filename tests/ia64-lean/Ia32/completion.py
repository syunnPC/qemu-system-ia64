# SPDX-License-Identifier: GPL-2.0-or-later
"""Extract scalar instruction completion state and debug trap arguments."""

import check as bridge


def projections(sources, body, require_same):
    x86 = sources["target/i386/cpu.h"]
    ia64 = sources["target/ia64/cpu.h"]
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    for name in ("RF_MASK", "TF_MASK", "HF_CPL_MASK", "HF_CPL_SHIFT", "EXCP01_DB"):
        yield bridge.macro(x86, name)
    for name in ("IA64_PSR_ID", "IA64_PSR_SS", "IA64_PSR_CPL_MASK", "IA64_PSR_CPL_SHIFT"):
        yield bridge.macro(ia64, name)
    writeback = bridge.macro(adapter, r"X86_AFTER_INSN_WRITEBACK\(s, decode\)")
    bridge.get_match(r"do \{\s*gen_update_cc_op\(s\);", writeback, "lazy flags committed before completion")
    bridge.get_match(r"}\s*gen_helper_ia32_complete_instruction\(\s*"
                     r"tcg_env, X86_IA32_COMPLETION_EIP\(s\)\);\s*} while \(0\)$",
                     writeback, "completion invocation")
    next_ip = bridge.macro(adapter, r"X86_IA32_COMPLETION_EIP\(s\)")
    require_same(next_ip.split(")", 1)[1], "((s)->pc_save == -1 ? cpu_eip : eip_next_tl(s))",
                 "completion EIP selection")
    run = body(sources, "target/ia64/ia32/excp_helper.c", "helper_ia32_complete_instruction")
    debug_flag, trap, vector, arg0, arg1 = bridge.get_match(
        r"if \((\(env->psr & IA64_PSR_SS\) \|\| \(eflags & TF_MASK\))\) \{\s*"
        r"code \|= ([^;]+);\s*}\s*if \(code\) \{\s*"
        r"ia32_leave_for_exception\(xenv, IA64_EXCP_IA32_EXCEPTION, (\w+),\s*"
        r"code, true, (\w+), (\w+), 0\);\s*}", run, "instruction completion debug trap"
    ).groups()
    if (arg0, arg1) != ("next_ip", "next_ip"):
        raise ValueError("Completion debug trap IP arguments changed")
    code = bridge.expression(run, "uint32_t code").replace("env->ia32_data_breakpoints", "breakpoints")
    clear_rf = bridge.get_match(r"xenv->eflags &= ([^;]+);", run, "completion clears RF")[1]
    clear_id = bridge.get_match(r"env->psr &= ([^;]+);", run, "completion clears PSR.id")[1]
    new_bp = bridge.expression(run, "env->ia32_data_breakpoints")
    sync = body(sources, "target/ia64/ia32/state.c", "ia64_ia32_sync_psr_cpl")
    new_psr = bridge.expression(sync, "env->psr").replace("env->psr", "psr").replace("env->ia32.hflags", "hflags")
    target = bridge.expression(run, "uint32_t next_ip").replace("xenv->segs[R_CS].base", "base")
    yield f"""
uint32_t cCompleteDebug(uint64_t psr, uint32_t eflags, uint32_t breakpoints) {{
    uint32_t code = {code};
    if ({debug_flag.replace("env->psr", "psr")}) {{ code = code | ({trap}); }}
    return code ? (({vector} << 8) | code) : 0;
}}
uint32_t cCompleteEflags(uint32_t raw) {{ return raw & ({clear_rf}); }}
uint64_t cCompletePsr(uint64_t psr, uint32_t hflags) {{ return ({new_psr}) & ({clear_id}); }}
uint32_t cCompleteBreakpointState(void) {{ return {new_bp}; }}
uint32_t cCompleteIP(uint64_t base, uint64_t next_eip) {{ return {target}; }}
"""


def exception_projections(sources, body, require_same):
    source = "target/ia64/ia32/excp_helper.c"
    cpu = sources["target/ia64/cpu.h"]
    for name in ("IA64_ISR_VECTOR_SHIFT", "IA64_ISR_CODE_MASK", "IA64_ISR_X"):
        yield bridge.macro(cpu, name)
    leave = body(sources, source, "ia32_leave_for_exception")
    restore = bridge.get_match(
        r"if \(retaddr\) \{\s*cpu_restore_state\(cs, retaddr\);\s*}\s*xenv->error_code = code;",
        leave, "exception restart before fields are committed"
    )
    after = leave[restore.end():]
    record = bridge.get_match(
        r"env->exception_state.fault_ip = fault_ip;\s*(.*?)\s*cpu_loop_exit\(cs\);\s*$",
        after, "exception state publication before CPU loop exit"
    )
    require_same(record[1], """
        env->exception_state.fault_imm = next_ip;
        env->exception_state.fault_slot = 0;
        env->exception_state.fault_exception = exception;
        env->exception_state.exception = exception;
        env->exception_state.ia32_trap = trap;
        cs->exception_index = exception;
    """, "IA-32 exception handoff")
    base = bridge.expression(after, "env->cr_isr")
    condition, suffix = bridge.get_match(r"if \(([^{}]+)\) \{\s*env->cr_isr \|= ([^;]+);\s*}",
                                         after, "fault-class debug exception ISR marker").groups()
    condition = condition.replace("exception == IA64_EXCP_IA32_EXCEPTION", "is_ia32_exception")
    next_eip = bridge.expression(after, "xenv->exception_next_eip").replace("xenv->segs[R_CS].base", "base")
    fault = body(sources, source, "ia32_raise_fault")
    bridge.get_match(
        r"ip = ia64_ia32_virtual_ip\(\(CPUIA64State \*\)xenv\);\s*"
        r"ia32_leave_for_exception\(xenv, IA64_EXCP_IA32_EXCEPTION, vector, error_code,\s*"
        r"false, ip, ip, retaddr\);\s*$", fault, "fault resumes at current IP")
    intercept = body(sources, source, "ia64_ia32_raise_intercept")
    bridge.get_match(
        r"ip = ia64_ia32_virtual_ip\(\(CPUIA64State \*\)xenv\);\s*"
        r"ia32_leave_for_exception\(xenv, IA64_EXCP_IA32_INTERCEPT, intercept, code,\s*"
        r"false, ip, ip, retaddr\);\s*$", intercept, "non-trap intercept resumes at current IP")
    yield f"""
uint64_t cExceptionIsr(uint32_t vector, uint32_t code, bool is_ia32_exception, bool trap) {{
    uint64_t isr = {base};
    if ({condition}) {{ isr = isr | ({suffix}); }}
    return isr;
}}
uint32_t cExceptionResume(uint32_t next_ip, uint64_t base) {{ return {next_eip}; }}
"""


def illegal_projections(sources, body, require_same):
    code = body(sources, "target/i386/tcg/translate.c", "gen_illegal_opcode")
    iim_part, code_part = bridge.get_match(
        r"^\s*#if X86_IA32_SYSTEM_ENV\s*uint64_t iim = 0;\s*uint32_t code = 0;\s*"
        r"target_ulong opcode_len = s->pc - s->ia32_opcode_pc;\s*"
        r"target_ulong prefix_len = s->ia32_opcode_pc - s->base.pc_next;\s*unsigned i;\s*"
        r"(for \(i = 0; i < MIN\(opcode_len, 8\); i\+\+\) \{.*?\})\s*"
        r"(if \(s->dflag == MO_32\).*?)\s*gen_update_cc_op\(s\);\s*gen_update_eip_cur\(s\);\s*"
        r"gen_helper_ia32_instruction_intercept\(tcg_env,\s*tcg_constant_i64\(iim\),\s*"
        r"tcg_constant_i32\(code\)\);\s*s->base.is_jmp = DISAS_NORETURN;",
        code, "legacy invalid instruction intercept"
    ).groups()
    result = body(sources, "target/ia64/ia32/excp_helper.c", "helper_ia32_instruction_intercept")
    require_same(result, """
        env->cr_iim = iim;
        ia64_ia32_raise_intercept(&env->ia32, IA64_IA32_INTERCEPT_INSTRUCTION, code, 0);
    """, "invalid instruction CR.iim and intercept delivery")
    fetch = bridge.get_match(r"translator_ldub\(X86_TRANSLATOR_ENV\(s->decode_env\),\s*&s->base,\s*"
                             r"s->ia32_opcode_pc \+ i\)", iim_part, "invalid instruction opcode byte")[0]
    iim_part = iim_part.replace(fetch, "(uint8_t)(bytes >> (8 * i))")
    # Unroll against the cap so the C lifter sees a concrete loop bound.
    iim_part = iim_part.replace("i < MIN(opcode_len, 8)", "i < 8")
    iim_part = iim_part.replace("iim |=", "if (i < opcode_len) iim |=")
    code_part = code_part.replace("s->dflag == MO_32", "data32").replace("s->aflag == MO_32", "address32")
    code_part = code_part.replace("s->prefix", "prefix").replace("s->override", "segment")
    for name in ("PREFIX_LOCK", "PREFIX_REPZ", "PREFIX_REPNZ"):
        yield bridge.macro(sources["target/i386/tcg/translate.c"], name)
    yield "#define MIN(a, b) ((a) < (b) ? (a) : (b))"
    yield f"""
uint64_t cIllegalIim(uint64_t bytes, uint8_t opcode_len) {{
    uint64_t iim = 0;
    unsigned i;
    {iim_part}
    return iim;
}}
uint32_t cIllegalCode(uint8_t prefix_len, bool data32, bool address32, uint8_t prefix, int8_t segment) {{
    uint32_t code = 0;
    {code_part}
    return code;
}}
"""


def pc_projections(sources, body):
    translate = "target/i386/tcg/translate.c"
    read = body(sources, translate, "eip_next_tl")
    relative, absolute = bridge.get_match(
        r"assert\(s->pc_save != -1\);\s*if \(tb_cflags\(s->base.tb\) & CF_PCREL\) \{\s*"
        r"TCGv ret = tcg_temp_new\(\);\s*tcg_gen_addi_tl\(ret, cpu_eip, ([^;]+)\);\s*return ret;\s*"
        r"} else if \(CODE64\(s\)\) \{\s*return tcg_constant_tl\(s->pc\);\s*}\s*else \{\s*"
        r"return tcg_constant_tl\(([^;]+)\);\s*}\s*\Z",
        read, "legacy completion EIP"
    ).groups()
    finish = body(sources, translate, "i386_tr_tb_stop")
    bridge.get_match(r"case DISAS_EOB_NEXT:\s*case DISAS_EOB_INHIBIT_IRQ:\s*"
                     r"assert\(dc->base.pc_next == dc->pc\);\s*gen_update_eip_cur\(dc\);",
                     finish, "sequential block-exit EIP update")
    commit = body(sources, translate, "gen_update_eip_cur")
    bridge.get_match(r"tcg_gen_addi_tl\(cpu_eip, cpu_eip, s->base.pc_next - s->pc_save\);.*?"
                     r"tcg_gen_movi_tl\(cpu_eip, \(uint32_t\)\(s->base.pc_next - s->cs_base\)\);",
                     commit, "fault restart or sequential block-exit EIP generation")
    translate_one = body(sources, translate, "i386_tr_translate_insn")
    bridge.get_match(r"dc->base.pc_next = dc->pc;", translate_one, "decoded instruction next PC")
    substitute = {"s->pc_save": "save", "s->pc": "pc", "s->cs_base": "base"}
    for name, replacement in substitute.items():
        relative = relative.replace(name, replacement)
        absolute = absolute.replace(name, replacement)
    yield f"""
uint64_t cRelativeEip(uint64_t pc, uint64_t save, uint64_t current) {{ return current + ({relative}); }}
uint32_t cAbsoluteEip(uint64_t pc, uint64_t base) {{ return {absolute}; }}
"""
