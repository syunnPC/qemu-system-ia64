# SPDX-License-Identifier: GPL-2.0-or-later
"""Lower the shared x86 translator's register lanes and signed immediates."""

import re

import check as bridge


def projections(sources, body, require_same):
    translate = "target/i386/tcg/translate.c"
    decode = "target/i386/tcg/decode-new.c.inc"
    emit = "target/i386/tcg/emit.c.inc"
    bridge.get_match(r"#ifdef TARGET_X86_64\s*#define REX_PREFIX.*?#else\s*#define REX_PREFIX\(S\)\s+false",
                     sources[translate], "legacy REX selection")
    high = body(sources, translate, "byte_reg_is_xH")
    require_same(high, "if (reg < 4 || REX_PREFIX(s)) { return false; } return true;",
                 "legacy byte selector")
    bridge.get_match(r"case X86_OP_IMM:\s*tcg_gen_movi_tl\(v, op->imm\);\s*break;",
                     body(sources, emit, "gen_load"), "immediate load")
    bridge.get_match(r"decode->immediate = op->imm = insn_get_signed\(env, s, op->ot\);",
                     sources[decode], "decoded immediate width")
    bridge.get_match(r"} else \{\s*gen_op_mov_v_reg\(s, op->ot, v, op->n\);\s*}\s*break;",
                     body(sources, emit, "gen_load"), "register load")
    bridge.get_match(r"} else \{\s*gen_op_mov_reg_v\(s, op->ot, op->n, v\);\s*}\s*break;",
                     body(sources, emit, "gen_writeback"), "register writeback")
    require_same(body(sources, translate, "gen_op_mov_reg_v"),
                 "gen_op_deposit_reg_v(s, ot, reg, NULL, t0);", "register deposit dispatch")

    read = body(sources, translate, "gen_op_mov_v_reg")
    offset, shift = bridge.get_match(
        r"^\s*if \(ot == MO_8 && byte_reg_is_xH\(s, reg\)\) \{\s*"
        r"tcg_gen_shri_tl\(t0, cpu_regs\[reg - (\d+)\], (\d+)\);\s*} else \{\s*"
        r"tcg_gen_mov_tl\(t0, cpu_regs\[reg\]\);\s*}\s*$", read, "register read lanes"
    ).groups()

    write = body(sources, translate, "gen_op_deposit_reg_v")
    writes = re.findall(r"tcg_gen_deposit_tl\(dest, cpu_regs\[reg(?: - (\d+))?\], t0, (\d+), (\d+)\);", write)
    neutral = re.sub(r"tcg_gen_deposit_tl\([^;]+;", "DEPOSIT;", write)
    require_same(neutral, """
    switch(ot) {
    case MO_8:
        if (byte_reg_is_xH(s, reg)) {
            dest = dest ? dest : cpu_regs[reg - 4];
            DEPOSIT;
            return cpu_regs[reg - 4];
        }
        dest = dest ? dest : cpu_regs[reg];
        DEPOSIT;
        break;
    case MO_16:
        dest = dest ? dest : cpu_regs[reg];
        DEPOSIT;
        break;
    case MO_32:
        dest = dest ? dest : cpu_regs[reg];
#if TARGET_LONG_BITS == 64
        tcg_gen_ext32u_tl(dest, t0);
#else
        tcg_gen_mov_tl(dest, t0);
#endif
        break;
#ifdef TARGET_X86_64
    case MO_64:
        dest = dest ? dest : cpu_regs[reg];
        tcg_gen_mov_tl(dest, t0);
        break;
#endif
    default:
        g_assert_not_reached();
    }
    return cpu_regs[reg];
    """, "register writeback lanes")
    if len(writes) != 3:
        raise ValueError("Expected three partial register writes")
    (high_offset, high_shift, high_width), (low_offset, low_shift, low_width), (
        word_offset, word_shift, word_width) = writes
    if high_offset != offset or low_offset or word_offset:
        raise ValueError("Inconsistent register destination lane")

    yield f"""uint8_t cRegisterIndex(uint8_t width, uint8_t reg) {{
        return width == 0 && reg >= 4 ? reg - {offset} : reg;
    }}
    uint64_t cRegisterRead(uint8_t width, uint8_t reg, uint64_t cell) {{
        return width == 0 && reg >= 4 ? cell >> {shift} : cell;
    }}"""
    def deposit(start, width):
        mask = ((1 << int(width)) - 1) << int(start)
        return f"(cell & ~UINT64_C({mask})) | ((value << {start}) & UINT64_C({mask}))"
    yield f"""uint64_t cRegisterWrite(uint8_t width, uint8_t reg, uint64_t cell, uint64_t value) {{
        if (width == 0 && reg >= 4) return {deposit(high_shift, high_width)};
        if (width == 0) return {deposit(low_shift, low_width)};
        if (width == 1) return {deposit(word_shift, word_width)};
        return (uint32_t)value;
    }}"""
    immediate = body(sources, decode, "insn_get_signed")
    casts = re.findall(r"case MO_(8|16|32):\s*ret = \((int\d+_t)\) x86_ld(?:ub|uw|l)_code\(env, s\);\s*break;", immediate)
    if [int(width) for width, _ in casts] != [8, 16, 32]:
        raise ValueError("Immediate extraction changed")
    yield ("uint64_t cImmediate(uint8_t width, uint32_t bytes) { " +
           " ".join(f"if (width == {index}) return (int64_t)({cast})bytes;"
                    for index, (_, cast) in enumerate(casts)) +
           " return 0; }")


def modrm_projections(sources, body, require_same):
    decode = "target/i386/tcg/decode-new.c.inc"
    translate = sources["target/i386/tcg/translate.c"]
    for key in ("R", "B"):
        bridge.get_match(rf"#else\s*#define REX_PREFIX\(S\)\s+false.*?^#define REX_{key}\(S\)\s+0$",
                         translate, f"legacy REX.{key}")
    modrm = body(sources, decode, "decode_modrm")
    mode, rm, register_case = bridge.get_match(
        r"int mod = ([^;]+);\s*int rm = ([^;]+);.*?if \((mod == \d+)\) \{\s*"
        r"op->n = rm;\s*if \(op->unit != X86_OP_MMX\) \{\s*op->n \|= REX_B\(s\);\s*}\s*return;",
        modrm, "ModRM register or memory selection"
    ).groups()
    memory_index = bridge.get_match(r"op->has_ea = true;\s*op->n = ([^;]+);", modrm,
                                    "ModRM memory index marker")[1]
    operands = body(sources, decode, "decode_op")
    for kind, label in (("E", "get_modrm"), ("G", "get_reg")):
        bridge.get_match(rf"case X86_TYPE_{kind}:\s*op->unit = X86_OP_INT;\s*goto {label};",
                         operands, f"integer {kind} operand dispatch")
    reg = bridge.get_match(r"get_reg:\s*op->n = ([^;]+);\s*"
                           r"if \(op->unit != X86_OP_MMX\) \{\s*op->n \|= REX_R\(s\);\s*}\s*break;",
                           operands, "ModRM reg field")[1]
    fixed = bridge.get_match(r"case X86_TYPE_0 \.\.\. X86_TYPE_7:\s*op->n = ([^;]+);\s*"
                             r"op->unit = X86_OP_INT;\s*break;", operands, "implicit accumulator")[1]
    require_same(fixed, "type - X86_TYPE_0", "fixed register selector")
    yield f"""
uint32_t cModRMOperands(uint8_t modrm) {{
    int mod = {mode};
    int rm = {rm};
    int reg = {reg.replace("get_modrm(s, env)", "modrm")};
    return ((uint32_t)reg << 8) | (uint8_t)({register_case} ? rm : ({memory_index}));
}}
"""
