# SPDX-License-Identifier: GPL-2.0-or-later
"""Recover LEA's register result without a data memory access."""

from hashlib import sha256
import re

import check as bridge


LEA_IR_PUBLICATION = {
    "target/i386/tcg/translate.c": {
        "gen_lea_modrm_1": "43fa73dd2926955cbb55c83ac9a589fd253e9565858d1b2d0ffca07936ae35e6",
        "gen_lea_v_seg_dest": "eb9156c079de275491ac19228b61f4e9c7347a5ff105a109476282faaf8fe913",
        "gen_op_deposit_reg_v": "6ea2481abbfc58e15975ea0f23075ebcd56d14af720de3c7d808945139e7891a",
        "gen_op_mov_reg_v": "7ecfc4b8a07e61528d1a56e39050b5927a9baad91760f16a23d88c888764f974",
    },
    "target/i386/tcg/emit.c.inc": {
        "gen_writeback": "abc13f74be1e798786eb284dbc2fbbb6d76c9b5addfda533425b9e65f2e463de",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_add_i64": "ed66ba29c6e2c5fd54351c37214b289376036272e5092f85581cb190eb7ae482",
        "tcg_gen_addi_i64": "2c11242e53180bb106a8016d3ff04091637cb970c497b4c551635655b0d10f37",
        "tcg_gen_shl_i64": "e8b5e2fb191a31ccd5a6f4c89ebdb219908babe006029fc62893e805ceee84c6",
        "tcg_gen_shli_i64": "3bd6729e8ab872b3a256d4e6c7e76d539ca69e8d0b8236cbad593b90c58b906f",
        "tcg_gen_ext16u_i64": "5d4f7a3c35cb0e3e59fc7c1ae8a15ec904b000a05cb5b2959910937235f5323a",
        "tcg_gen_ext32u_i64": "1415476ef4aa5f60f552bc71f3ad6bcff7dccc1e47f37a9ba3bc56885cc53456",
        "tcg_gen_and_i64": "97dda414a58c6828727c3a8d714aa399712a229c57f6aae3afa098f992e3a6de",
    },
    "tcg/tcg-op-ldst.c": {
        "tcg_gen_ext_i64": "667bde7449b6fa9f6f1e94a0546de5e2198c7f7c3c21d191427983ba2205d911",
    },
}

def projections(sources, body, require_same):
    for path, functions in LEA_IR_PUBLICATION.items():
        for function, expected in functions.items():
            actual = re.sub(r"\s+", "", body(sources, path, function)).encode()
            if sha256(actual).hexdigest() != expected:
                raise ValueError(f"LEA generic IR publication changed in {function}")
    wrappers = sources["include/tcg/tcg-op.h"]
    for function in ("add", "addi", "shli", "ext", "ext32u", "deposit"):
        bridge.get_match(rf"^#define tcg_gen_{function}_tl\s+tcg_gen_{function}_i64$",
                         wrappers, f"LEA {function} generic wrapper")
    decode = "target/i386/tcg/decode-new.c.inc"
    header = sources["target/i386/tcg/decode-new.h"]
    emit = "target/i386/tcg/emit.c.inc"
    root = bridge.get_match(r"static const X86OpEntry opcodes_root\[256\]\s*=\s*\{(.*?)\n\};",
                            sources[decode], "LEA primary opcode table")[1]
    opcode = bridge.get_match(r"\[(0x[\dA-Fa-f]+)\]\s*=\s*X86_OP_ENTRYwr\(LEA,\s*G,v,\s*M,v,\s*nolea\)",
                              root, "LEA register and memory-address operand types")[1]
    require_same(bridge.macro(sources[decode],"nolea"),
                 "#define nolea .special = X86_SPECIAL_NoLoadEA,", "LEA data-memory suppression")
    bridge.get_match(r"case X86_TYPE_M:\s*get_modrm_mem:\s*modrm = get_modrm\(s, env\);\s*"
                     r"if \(\(modrm >> 6\) == 3\) \{\s*return false;", body(sources,decode,"decode_op"),
                     "LEA excludes ModRM register form")
    require_same(body(sources, decode, "get_modrm"), """
        if (!s->has_modrm) {
            s->modrm = x86_ldub_code(env, s);
            s->has_modrm = true;
        }
        return s->modrm;
    """, "LEA consumes the ModRM byte once")
    require_same(body(sources,emit,"gen_LEA"),
                 "TCGv ea = gen_lea_modrm_1(s, decode->mem, false);"
                 "gen_lea_v_seg_dest(s, s->aflag, s->T0, ea, -1, -1);", "LEA offset with no segment")
    bridge.get_match(r"typedef enum\s+\w*\s*\{\s*X86_OP_SKIP\s*,", header,
                     "zero-initialized LEA address operand unit")
    driver = body(sources, decode, "disas_insn")
    bridge.get_match(
        r"bool accept_lock = false;.*?if \(!decode_insn\(s, env, decode_func, &decode\)\) "
        r"\{\s*goto illegal_op;\s*\}.*?if \(\(s->prefix & PREFIX_LOCK\) && !accept_lock\)"
        r" \{\s*goto illegal_op;\s*\}.*?illegal_op:\s*gen_illegal_opcode\(s\);\s*return;",
        driver, "LEA invalid operand and LOCK select Instruction Intercept")
    bridge.get_match(
        r"if \(e->op1 != X86_TYPE_None &&\s*"
        r"!decode_op\(s, env, decode, &decode->op\[1\], e->op1, decode->b\)\) "
        r"\{\s*return false;\s*\}",
        body(sources, decode, "decode_insn"), "LEA ModRM rejection propagates")
    bridge.get_match(
        r"gen_update_cc_op\(s\);\s*gen_update_eip_cur\(s\);\s*"
        r"gen_helper_ia32_instruction_intercept\(tcg_env,\s*tcg_constant_i64\(iim\),\s*"
        r"tcg_constant_i32\(code\)\);\s*s->base.is_jmp = DISAS_NORETURN;",
        body(sources, "target/i386/tcg/translate.c", "gen_illegal_opcode"),
        "LEA intercept publishes the IIM and status and terminates the TB")
    bridge.get_match(r"memset\(&decode, 0, sizeof\(decode\)\);.*?"
                     r"if \(decode.e.special != X86_SPECIAL_NoLoadEA &&",
                     driver, "LEA does not perform the ordinary data access preflight")
    bridge.get_match(r"switch \(op->unit\) \{\s*case X86_OP_SKIP:\s*return;",
                     body(sources, emit, "gen_load"), "LEA avoids a data load")
    yield f"""
uint16_t cLeaForm(uint8_t raw, uint8_t modrm, bool code32, bool override, bool locked) {{
    if (raw != {opcode} || (modrm >> 6) == 3) return 0;
    unsigned width = code32 ^ override ? 2 : 1;
    return ((uint16_t)locked << 6) | 32 | (width << 3) | ((modrm >> 3) & 7);
}}
"""


def lifecycle_projections(sources, body, require_same):
    translate = "target/i386/tcg/translate.c"
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    loop = body(sources, "accel/tcg/translator.c", "translator_loop")
    bridge.get_match(
        r"if \(db->is_jmp != DISAS_NEXT\) \{\s*break;\s*\}.*?"
        r"if \(tcg_op_buf_full\(\) \|\| db->num_insns >= db->max_insns\) \{"
        r"\s*db->is_jmp = DISAS_TOO_MANY;\s*break;\s*\}.*?ops->tb_stop\(db, cpu\);",
        loop, "generic sequential TB budget and stop dispatch")
    bridge.get_match(r"dc->cs_base = dc->base.tb->cs_base;\s*dc->pc_save = dc->base.pc_next;",
                     body(sources, translate, "i386_tr_init_disas_context"),
                     "IA-32 entry initializes saved translation PC")
    require_same(body(sources, translate, "gen_op_jmp_v"),
                 "tcg_gen_mov_tl(cpu_eip, dest); s->pc_save = -1;",
                 "IA-32 indirect transfer saves runtime EIP and invalidates saved translation PC")
    bridge.get_match(r"if \(psr & IA64_PSR_IS\) \{\s*uint32_t cs_base = xenv->segs\[R_CS\].base;"
                     r".*?return \(TCGTBCPUState\) \{\s*\.pc = \(uint32_t\)\(cs_base \+ xenv->eip\),"
                     r"\s*\.cs_base = cs_base,", body(sources, "target/ia64/cpu.c", "ia64_get_tb_cpu_state"),
                     "IA-32 TB entry zero-extends the modular linear PC")
    for emitter, stop_request in (("gen_JMP_m", "DISAS_JUMP"), ("gen_RET", "DISAS_JUMP"),
                                    ("gen_RETF", "DISAS_EOB_ONLY")):
        bridge.get_match(r"gen_op_jmp_v\(s, s->T0\);.*?s->base.is_jmp = " + stop_request + r";\s*$",
                         body(sources, "target/i386/tcg/emit.c.inc", emitter),
                         f"{emitter} cannot continue after invalidating saved PC")
    bridge.get_match(r"gen_op_jmp_v\(s, s->T0\);.*?s->base.is_jmp = DISAS_JUMP;\s*$",
                     body(sources, translate, "gen_far_jmp"),
                     "far jump cannot continue after invalidating saved PC")
    translate_slot = body(sources, translate, "i386_tr_translate_insn")
    masks = bridge.get_match(
        r"dc->base.pc_next = dc->pc;\s*if \(dc->base.is_jmp == DISAS_NEXT\) \{\s*"
        r"if \(dc->flags & \((HF_\w+_MASK \| HF_\w+_MASK)\)\) \{\s*"
        r"dc->base.is_jmp = DISAS_EOB_NEXT;\s*\} else if "
        r"\(!translator_is_same_page\(&dc->base, dc->base.pc_next\)\) \{\s*"
        r"dc->base.is_jmp = DISAS_TOO_MANY;", translate_slot, "sequential IA-32 TB end classification")[1]
    for mask in masks.split(" | "):
        yield bridge.macro(sources["target/i386/cpu.h"], mask)
        yield bridge.macro(sources["target/i386/cpu.h"], mask.replace("_MASK", "_SHIFT"))
    stop = body(sources, translate, "i386_tr_tb_stop")
    bridge.get_match(r"case DISAS_NORETURN:\s*break;\s*case DISAS_TOO_MANY:"
                     r"\s*gen_update_cc_op\(dc\);\s*gen_jmp_rel_csize\(dc, 0, 0, false\);\s*break;",
                     stop, "IA-32 no-return and sequential budget stop")
    bridge.get_match(r"case DISAS_EOB_NEXT:\s*case DISAS_EOB_INHIBIT_IRQ:\s*"
                     r"assert\(dc->base.pc_next == dc->pc\);\s*gen_update_eip_cur\(dc\);"
                     r"\s*case DISAS_EOB_ONLY:\s*case DISAS_EOB_RECHECK_TF:\s*case DISAS_JUMP:"
                     r"\s*gen_eob\(dc, dc->base.is_jmp\);", stop, "IA-32 state commit at forced TB stop")
    bridge.get_match(r"#define X86_TB_FLAGS\(flags\).*?\(flags\)", adapter, "IA-32 TB flags adapter")
    eob = body(sources, translate, "gen_eob")
    bridge.get_match(
        r"gen_update_cc_op\(s\);.*?if \(s->flags & HF_INHIBIT_IRQ_MASK\) \{"
        r"\s*gen_reset_hflag\(s, HF_INHIBIT_IRQ_MASK\);\s*inhibit_reset = true;"
        r".*?if \(s->flags & HF_RF_MASK\) \{\s*gen_reset_eflags\(s, RF_MASK\);\s*\}"
        r".*?else if \(s->flags & HF_TF_MASK\) \{\s*gen_helper_single_step\(tcg_env\);\s*\}"
        r"\s*else if \(mode == DISAS_JUMP &&\s*!inhibit_reset\) \{\s*"
        r"tcg_gen_lookup_and_goto_ptr\(\);\s*\} else \{\s*tcg_gen_exit_tb\(NULL, 0\);\s*\}",
        eob, "IA-32 sequential end-of-block flag and exit requests")
    branch = body(sources, translate, "gen_jmp_rel")
    bridge.get_match(r"if \(use_goto_tb && translator_use_goto_tb\(&s->base, new_pc\)\) \{"
                     r".*?tcg_gen_goto_tb\(tb_num\);\s*tcg_gen_exit_tb\(s->base.tb, tb_num\);"
                     r".*?if \(s->jmp_opt\) \{\s*gen_eob\(s, DISAS_JUMP\);\s*\}"
                     r" else \{\s*gen_eob\(s, DISAS_EOB_ONLY\);",
                     branch, "IA-32 sequential direct-chain and slow stop")
    require_same(body(sources, "accel/tcg/translator.c", "translator_use_goto_tb"),
                 "if (tb_cflags(db->tb) & CF_NO_GOTO_TB) { return false; } "
                 "return translator_is_same_page(db, dest);", "shared direct-chain gate")
    yield f"""
uint8_t cLeaTBEnd(uint32_t flags, bool samePage, bool opBufferFull, bool exhausted) {{
    if (flags & ({masks})) return 1;
    if (!samePage) return 2;
    if (opBufferFull || exhausted) return 2;
    return 0;
}}
"""


def lifecycle_wrappers(root):
    from HelperEmitters import check as wrappers

    ia64 = wrappers.read("target/ia64/helper.h", root)
    bridge.get_match(r'^#define raise_exception ia32_raise_exception\s*'
                     r'#define rsm ia32_rsm\s*#include "target/i386/helper.h"$',
                     ia64, "IA-32 shared helper include and exception alias")
    source = wrappers.read("target/i386/helper.h", root)
    step = bridge.get_match(r"^DEF_HELPER_FLAGS_1\(single_step, TCG_CALL_NO_WG, noreturn, env\)$",
                            source, "IA-32 single-step helper declaration")[0]
    gp = bridge.get_match(r"^DEF_HELPER_FLAGS_2\(raise_exception, TCG_CALL_NO_WG, noreturn, env, int\)$",
                          source, "IA-32 signed GP helper declaration")[0]
    generic = wrappers.read("tcg/tcg.c", root)
    bridge.get_match(
        r"case TCG_CALL_ARG_EXTEND:\s*kind = TCG_CALL_ARG_EXTEND_U \+ \(typecode & 1\);"
        r"\s*layout_arg_1\(&cum, info, kind\);",
        bridge.c_function(generic, "init_call_layout")[1], "signed argument layout selection")
    bridge.get_match(
        r"if \(loc->kind == TCG_CALL_ARG_EXTEND_S\) \{\s*tcg_gen_ext_i32_i64\(temp, orig\);"
        r"\s*\} else \{\s*tcg_gen_extu_i32_i64\(temp, orig\);\s*\}"
        r"\s*op->args\[pi\+\+\] = tcgv_i64_arg\(temp\);",
        bridge.c_function(generic, "tcg_gen_callN")[1], "signed argument publication")
    bridge.get_match(
        r"^\s*tcg_gen_op2\(INDEX_op_ext_i32_i64, TCG_TYPE_I64,\s*"
        r"tcgv_i64_arg\(ret\), tcgv_i32_arg\(arg\)\);\s*$",
        bridge.c_function(wrappers.read("tcg/tcg-op.c", root), "tcg_gen_ext_i32_i64")[1],
        "generic signed i32 to i64 opcode")
    records = {"single_step": ("noreturn", ["env"], 2),
               "ia32_raise_exception": ("noreturn", ["env", "int"], 2)}
    compiled = wrappers.ast_projection(records, step + "\n" + gp.replace("raise_exception", "ia32_raise_exception"), root)
    layouts = wrappers.call_layouts(root)
    lines = ["namespace IA64HelperEmitters"]
    for name, label in (("single_step", "compiledIa32SingleStep"),
                        ("ia32_raise_exception", "compiledIa32RaiseException")):
        lines.append(f"def {label} : Host → Wrapper")
        for host in wrappers.HOSTS:
            wrapper = compiled[host, "wrappers"][name]
            metadata = compiled[host, "metadata"][name]
            lines.append(f"  | .{host} => {wrappers.wrapper_term(wrapper, metadata, layouts[wrapper.call_arity])}")
    lines.append("end IA64HelperEmitters")
    return "\n".join(lines)


def entry_fetch_projections(sources, body, require_same):
    translate = "target/i386/tcg/translate.c"
    decoder = "target/i386/tcg/decode-new.c.inc"
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    cpu = sources["target/ia64/cpu.h"]
    for flag, bit in (("IS", 34), ("DFH", 19)):
        require_same(bridge.macro(cpu, f"IA64_PSR_{flag}"),
                     f"#define IA64_PSR_{flag} (1ULL << {bit})", f"LEA state uses PSR.{flag}")
    require_same(bridge.macro(sources["target/i386/cpu.h"], "HF_CS32_SHIFT"),
                 "#define HF_CS32_SHIFT 4", "LEA default code width flag")
    source = body(sources, "target/ia64/translate/translate.c", "ia64_translate_code")
    bridge.get_match(r"if \(tb->flags & IA64_TB_FLAG_PSR_IS\) \{\s*"
                     r"ia64_ia32_translate_code\(cs, tb, max_insns, pc, host_pc\);\s*\} else \{",
                     source, "native IA-32 translation entry")
    require_same(bridge.macro(adapter, r"X86_SPLIT_NEAR_PAGE_END\(s\)").split(")", 1)[1],
                 "true", "IA-32 near-page-end split override")
    bridge.get_match(
        r"if \(X86_SPLIT_NEAR_PAGE_END\(dc\) && dcbase->num_insns > 1 &&"
        r"\s*\(dcbase->pc_next & ~TARGET_PAGE_MASK\) >=\s*TARGET_PAGE_SIZE - X86_MAX_INSN_LENGTH\) \{"
        r".*?tcg_remove_ops_after\(dc->prev_insn_end\);.*?dc->base.is_jmp = DISAS_TOO_MANY;"
        r"\s*return;\s*\}\s*X86_GEN_CODE_FETCH_CHECK\(dc\);",
        body(sources, translate, "i386_tr_translate_insn"), "IA-32 split before checked fetch")
    require_same(body(sources, translate, "gen_exception_gpf"),
                 "gen_exception(s, EXCP0D_GPF);", "IA-32 code-fetch GP vector")
    require_same(body(sources, translate, "gen_exception"),
                 "gen_update_cc_op(s); gen_update_eip_cur(s); "
                 "X86_GEN_HELPER_RAISE_EXCEPTION(tcg_env, tcg_constant_i32(trapno)); "
                 "s->base.is_jmp = DISAS_NORETURN;", "IA-32 code-fetch GP publication order")
    require_same(bridge.macro(adapter, "X86_GEN_HELPER_RAISE_EXCEPTION"),
                 "#define X86_GEN_HELPER_RAISE_EXCEPTION gen_helper_ia32_raise_exception",
                 "IA-32 exception helper alias")
    bridge.get_match(r"env->ia32_data_breakpoints = 0;\s*"
                     r"ia64_ia32_check_fetch_fault_priority\(env, env->ip, GETPC\(\)\);",
                     body(sources, "target/ia64/ia32/excp_helper.c", "helper_ia32_code_fetch_check"),
                     "IA-32 instruction fetch clears data-breakpoint state")
    advance = body(sources, decoder, "advance_pc")
    bridge.get_match(
        r"if \(s->base.num_insns > 1 &&\s*!translator_is_same_page\(&s->base, s->pc \+ num_bytes - 1\)\)"
        r" \{\s*siglongjmp\(s->jmpbuf, 2\);\s*\}\s*"
        r"if \(unlikely\(!X86_CODE_FETCH_VALID\(env, pc, num_bytes\)\)\) \{"
        r".*?if \(X86_CODE_FETCH_FAULT_PROBES_SECOND_PAGE\(\s*env, s->base.pc_next, pc, num_bytes\)\) \{"
        r".*?translator_ldub\(X86_TRANSLATOR_ENV\(env\), &s->base, page2\);.*?"
        r"s->pc \+= num_bytes;\s*siglongjmp\(s->jmpbuf, 1\);\s*\}\s*s->pc \+= num_bytes;",
        advance, "IA-32 fetch split and code segment fault priority")
    bridge.get_match(
        r"if \(unlikely\(cur_insn_len\(s\) > X86_MAX_INSN_LENGTH\)\) \{"
        r"\s*if \(\(\(s->pc - 1\) \^ \(pc - 1\)\) & TARGET_PAGE_MASK\) \{"
        r"\s*\(void\)translator_ldub\(X86_TRANSLATOR_ENV\(env\), &s->base,"
        r"\s*\(s->pc - 1\) & TARGET_PAGE_MASK\);\s*\}\s*"
        r"siglongjmp\(s->jmpbuf, 1\);\s*\}\s*return pc;",
        advance, "IA-32 over-length fetch probes page before GP")
    yield bridge.macro(sources[decoder], "X86_MAX_INSN_LENGTH")
    yield bridge.macro(sources["target/ia64/cpu-param.h"], "TARGET_PAGE_BITS")
    yield """
bool cIa32SplitBeforeFetch(bool subsequent, uint16_t pageOffset) {
    return subsequent && pageOffset >= ((1U << TARGET_PAGE_BITS) - X86_MAX_INSN_LENGTH);
}
uint8_t cIa32AdvanceFetch(bool subsequent, bool samePage, bool validFetch,
                          bool boundsProbe, bool lengthProbe, uint8_t length) {
    if (subsequent && !samePage) return 1;
    if (!validFetch) return boundsProbe ? 3 : 2;
    if (length > X86_MAX_INSN_LENGTH) return lengthProbe ? 3 : 2;
    return 0;
}
"""
