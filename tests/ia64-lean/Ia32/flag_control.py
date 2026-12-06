# SPDX-License-Identifier: GPL-2.0-or-later
"""Extract the implicit flag-control opcodes and legacy prefix scanner."""

from hashlib import sha256
import re

import check as bridge


# Shared decoder and helper bodies used by the no-operand projection.
BODIES = {
    "target/i386/tcg/decode-new.c.inc": {
        "advance_pc": "631b3acd8a4cc0ed3e8c0ec8cf2d37dcd5b7ac4dbd702be555c4f6139102ae8b",
        "decode_insn": "4cfd4b771f48555ffe005f94e8e50d34541732f65bd3cad3679a0eaeb85dd9a0",
        "validate_sse_prefix": "6d91f2ccca88cc50a4f10d71893b9232e1e0e37bfa551d5d17842e892cdb2aaa",
        "validate_vex": "adbe1c703df987fce8b5a4e9f1c2188a42e6ba93844a3ccd6d991f275fc4ee02",
        "disas_insn": "749151293ecbd5f22974973024726b87e1313d24dd26f25cb28e211befd57bf4",
    },
    "target/i386/tcg/translate.c": {
        "gen_mov_eflags": "253ed1da3c0e4340b63d972815459e8b01c2ea37ac29ed1a400cb35a8d34ea85",
        "i386_tr_translate_insn": "ddf88c2370ec6efc50b8c3ec87edfd1aff95271f285a916e4dd77fc6c004d16b",
        "i386_tr_tb_stop": "e2ae1f11369cf1b4a830a3f03f0fbdaa1b8cf15107060e5f8c9d51bedeacf32e",
    },
    "target/ia64/ia32/excp_helper.c": {
        "helper_ia32_check_disabled_fp": "14a028c7df288478d48fa9a3edd89db0f04f18633d8c002c516e7e5136ba907f",
        "helper_ia32_complete_instruction": "8a9a3804e38b56452bab608c9b1c98bc39bf96540f6ddaab4af6637083de0199",
    },
    "target/ia64/ia32/state.c": {
        "ia64_ia32_sync_psr_cpl": "042b5fc9d26425393b20651a91840bff339a35fb5e08f9dd92f486458c59f6ae",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_st_i32": "12c7505e473a02cff1afc4e8159de7b8f740d136c926a248a2674682f1849e52",
        "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
        "tcg_gen_ori_i64": "6b8ffe10b5993200f000f1e7369102b18fe206f2513d19f37724a8a68cb7d1fb",
        "tcg_gen_xori_i64": "79ddd3330780525fe7f1812fa79ff7505e3e81847de9a6bcd49892787c4f4770",
    },
}


ADAPTER = {
    "X86_SYSTEM_INSTRUCTION_INTERCEPT": "6fd5534b435f98ca16a5095704cc33be2d020f93d1364fdd3b909d7da25d9779",
    "X86_GEN_DISABLED_FP_CHECK": "d73ca4a6d76ab860bea65c491e648cb7dae3c8d96e333fab3726c41a06263fdc",
    "X86_GEN_PENDING_FP_CHECK": "7cd983f69137e8eeef56010424f31e3695a3917591006b666b9c73ffa120457c",
    "X86_IA32_SSE_INSTRUCTION": "98700996ddd6f78831a1160e5e8f55949a96788e3c7cc465990724c2a961bbd1",
    "X86_GEN_SSE_EXCEPTION_BEGIN": "de4f5c927248ef7b00be5ffa83658894ddc6cc42ebf8f9636b43b6376de6fbd3",
    "X86_GEN_SSE_EXCEPTION_END": "a054dca9ead054d4b5872c8dbb38f773127c73710edce20252937bf2507c1b8e",
    "X86_AFTER_INSN_WRITEBACK": "65a209757e62bef213ff451f6def862525908884a91b90c3e6b8951e220c0438",
}


def check_fragment(sources, body, require_same):
    for path, functions in BODIES.items():
        for name, expected in functions.items():
            actual = sha256(re.sub(r"\s+", "", body(sources, path, name)).encode()).hexdigest()
            if actual != expected:
                raise ValueError(f"Flag-control projection changed for {name}")

    decode = sources["target/i386/tcg/decode-new.c.inc"]
    emit = "target/i386/tcg/emit.c.inc"
    header = sources["target/i386/tcg/decode-new.h"]
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    require_same(body(sources, "target/i386/tcg/decode-new.c.inc", "decode_root"),
                 "*entry = opcodes_root[*b];", "primary flag-control decode")
    entry3 = bridge.macro(decode, r"X86_OP_ENTRY3\(op, op0_, s0_, op1_, s1_, op2_, s2_, \.\.\.\)")
    require_same(entry3.split(")", 1)[1], """{
        .gen = glue(gen_, op),
        .op0 = glue(X86_TYPE_, op0_), .s0 = glue(X86_SIZE_, s0_),
        .op1 = glue(X86_TYPE_, op1_), .s1 = glue(X86_SIZE_, s1_),
        .op2 = glue(X86_TYPE_, op2_), .s2 = glue(X86_SIZE_, s2_),
        ## __VA_ARGS__
    }""", "zero-initialized flag-control decoder metadata")
    for tag in ("X86_TYPE_None", "X86_OP_SKIP", "X86_FEAT_None", "X86_SPECIAL_None", "X86_VEX_None"):
        bridge.get_match(rf"typedef enum\s+\w*\s*\{{\s*{tag}\s*,", header, tag)
    for name, result in (("gen_load", "return;"), ("gen_writeback", "break;")):
        bridge.get_match(
            r"^\s*X86DecodedOp \*op = &decode->op\[opn\];\s*switch \(op->unit\) \{\s*"
            r"case X86_OP_SKIP:\s*" + re.escape(result),
            body(sources, emit, name), f"flag-control absent operand {name}")
    for macro_name, expected in ADAPTER.items():
        actual = bridge.macro(adapter, rf"{macro_name}\(.*?\)")
        if sha256(re.sub(r"\s+", "", actual).encode()).hexdigest() != expected:
            raise ValueError(f"Flag-control adapter projection changed for {macro_name}")
    translate = sources["target/i386/tcg/translate.c"]
    require_same(body(sources, "target/i386/tcg/translate.c", "cur_insn_len"),
                 "return s->pc - s->base.pc_next;", "legacy instruction length")
    require_same(bridge.macro(decode, "X86_MAX_INSN_LENGTH"), "#define X86_MAX_INSN_LENGTH 15",
                 "legacy instruction byte limit")
    require_same(bridge.macro(translate, "PREFIX_LOCK"), "#define PREFIX_LOCK 0x04", "LOCK bit")
    bridge.get_match(r"case X86_FEAT_None:\s*return true;",
                     body(sources, "target/i386/tcg/decode-new.c.inc", "has_cpuid_feature"),
                     "flag-control CPUID admission")
    bridge.get_match(
        r"if \(tb->flags & IA64_TB_FLAG_PSR_IS\) \{\s*"
        r"ia64_ia32_translate_code\(cs, tb, max_insns, pc, host_pc\);",
        sources["target/ia64/translate/translate.c"], "IA-32 mode dispatch gate")
    for op in ("andi", "ori", "xori"):
        bridge.get_match(rf"(?m)^#define tcg_gen_{op}_tl tcg_gen_{op}_i64$",
                         sources["include/tcg/tcg-op.h"], f"flag-control TCG {op}")
    load = body(sources, "target/i386/tcg/decode-new.c.inc", "x86_ldub_code")
    count, = bridge.get_match(
        r"^\s*return translator_ldub\(X86_TRANSLATOR_ENV\(env\), &s->base,\s*"
        r"advance_pc\(env, s, (\d+)\)\);\s*\Z", load, "flag-control byte advance").groups()
    csize = body(sources, "target/i386/tcg/translate.c", "gen_jmp_rel_csize")
    require_same(csize, "gen_jmp_rel(s, CODE32(s) ? MO_32 : MO_16, diff, tb_num, taken_branch);",
                 "sequential exit uses code size")
    jump = body(sources, "target/i386/tcg/translate.c", "gen_jmp_rel")
    mask16, mask32 = bridge.get_match(
        r"if \(!CODE64\(s\)\) \{\s*if \(ot == MO_16\) \{\s*mask = ([^;]+);.*?"
        r"} else \{\s*mask = ([^;]+);\s*}\s*}\s*new_eip &= mask;",
        jump, "ordinary sequential EIP mask").groups()
    bridge.get_match(r"tcg_gen_andi_tl\(cpu_eip, cpu_eip, mask\);", jump, "relative exit narrowing")
    bridge.get_match(r"tcg_gen_movi_tl\(cpu_eip, new_eip\);", jump, "absolute exit next EIP")
    bridge.get_match(r"case DISAS_TOO_MANY:\s*gen_update_cc_op\(dc\);\s*"
                     r"gen_jmp_rel_csize\(dc, 0, 0, false\);",
                     body(sources, "target/i386/tcg/translate.c", "i386_tr_tb_stop"),
                     "sequential block exit")
    return count, mask16, mask32


def projections(sources, body, require_same):
    decode_file = "target/i386/tcg/decode-new.c.inc"
    emit_file = "target/i386/tcg/emit.c.inc"
    translate = "target/i386/tcg/translate.c"
    decode = sources[decode_file]
    count, mask16, mask32 = check_fragment(sources, body, require_same)
    yield f"uint64_t cFlagNextPc(uint64_t pc) {{ return pc + {count}; }}"
    yield f"uint32_t cFlagExitMask(bool code32) {{ return code32 ? {mask32} : {mask16}; }}"
    root = bridge.get_match(r"static const X86OpEntry opcodes_root\[256\]\s*=\s*\{(.*?)\n\};",
                            decode, "IA-32 root table")[1]
    entry0 = bridge.macro(decode, r"X86_OP_ENTRY0\(op, \.\.\.\)")
    require_same(entry0.split(")", 1)[1],
                 "X86_OP_ENTRY3(op, None, None, None, None, None, None, ## __VA_ARGS__)",
                 "flag-control implicit operands")
    require_same(body(sources, translate, "gen_compute_eflags"),
                 "gen_mov_eflags(s, cpu_cc_src); set_cc_op(s, CC_OP_EFLAGS);",
                 "materialize lazy flags before updating carry")
    numbering = {"CLC": 1, "STC": 2, "CMC": 3, "CLD": 4, "STD": 5}
    codes = {name: int(raw, 16) for raw, name in re.findall(
        r"\[(0x[\da-fA-F]+)\]\s*=\s*X86_OP_ENTRY0\((CLC|STC|CMC|CLD|STD)\)\s*,", root
    )}
    if codes.keys() != numbering.keys():
        raise ValueError("implicit flag-control opcode map changed")
    yield "uint16_t cFlagControlSelect(uint8_t raw, bool locked) {"
    for name, tag in numbering.items():
        yield f"    if (raw == {codes[name]}) return {tag} | ((uint16_t)locked << 8);"
    yield "    return 0; }"

    for name, operator in (("CLC", "&"), ("STC", "|"), ("CMC", "^")):
        source = body(sources, emit_file, f"gen_{name}")
        value = bridge.get_match(
            r"^\s*gen_compute_eflags\(s\);\s*tcg_gen_(andi|ori|xori)_tl\("
            r"cpu_cc_src, cpu_cc_src, ([^;]+)\);\s*\Z", source, f"{name} carry update"
        ).groups()
        emit_ops = {"andi": "&", "ori": "|", "xori": "^"}
        if emit_ops[value[0]] != operator:
            raise ValueError(f"Unexpected {name} carry primitive")
        yield f"uint32_t c{name}(uint32_t raw) {{ return raw {operator} ({value[1]}); }}"
    for name in ("CLD", "STD"):
        value = bridge.get_match(
            r"^\s*tcg_gen_st_i32\(tcg_constant_i32\(([-0-9]+)\), tcg_env, "
            r"offsetof\(CPUX86State, df\)\);\s*\Z",
            body(sources, emit_file, f"gen_{name}"), f"{name} string direction update"
        )[1]
        yield f"int32_t c{name}(void) {{ return {value}; }}"

    for name in ("PREFIX_DATA", "PREFIX_ADR"):
        yield bridge.macro(sources[translate], name)
    for reg in ("ES", "CS", "SS", "DS", "FS", "GS"):
        name = f"R_{reg}"
        yield f"#define {name} " + bridge.get_match(rf"\b{name}\s*=\s*(\d+),",
                                                    sources["target/i386/cpu.h"], name)[1]
    prefixes = bridge.get_match(
        r"switch \(b\) \{\s*(case 0xf3:.*?case 0x67:.*?goto next_byte;)\s*#ifdef TARGET_X86_64",
        decode, "shared legacy prefix scan"
    )[1]
    prefixes = prefixes.replace("s->prefix", "bits").replace("s->override", "segment")
    prefixes = re.sub(r"bits (\||&)= ([^;]+);", r"bits = bits \1 (\2);", prefixes)
    prefixes = prefixes.replace("goto next_byte;", "return 0x10000 | ((uint32_t)segment << 8) | bits;")
    yield f"""
uint32_t cPrefixStep(uint8_t b, uint8_t bits, uint8_t segment) {{
    switch (b) {{
        {prefixes}
        default: return ((uint32_t)segment << 8) | bits;
    }}
}}
"""
