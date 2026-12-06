# SPDX-License-Identifier: GPL-2.0-or-later
"""IA-32 BSWAP decode and source-projected generic byte-swap fallback."""

import re

import check as bridge


def projections(sources, body, require_same):
    decode = "target/i386/tcg/decode-new.c.inc"
    emitter = "target/i386/tcg/emit.c.inc"
    tcg = "tcg/tcg-op.c"
    src = sources[decode]
    table = bridge.get_match(r"static const X86OpEntry opcodes_0F\[256\]\s*=\s*\{(.*?)\n\};",
                             src, "IA-32 0F opcode map")[1]
    rows = re.findall(r"\[0x([0-9A-Fa-f]+)\]\s*=\s*X86_OP_ENTRY1\(BSWAP,\s*LoBits,y\)", table)
    if len(rows) != 8:
        raise ValueError("BSWAP must supply all eight opcode register slots")
    root = bridge.get_match(r"static const X86OpEntry opcodes_root\[256\]\s*=\s*\{(.*?)\n\};",
                            src, "IA-32 opcode root")[1]
    primary = bridge.get_match(r"\[(0x[0-9A-Fa-f]+)\]\s*=\s*X86_OP_GROUP0\(0F\)", root, "0F map prefix")[1]
    entry = bridge.macro(src, r"X86_OP_ENTRY1\(op, op0, s0, \.\.\.\)")
    require_same(entry.split(")", 1)[1],
                 "X86_OP_ENTRY3(op, op0, s0, 2op, s0, None, None, ## __VA_ARGS__)",
                 "BSWAP reads and writes the same register operand")
    bridge.get_match(r"case X86_TYPE_2op:\s*\*op = decode->op\[0\];\s*break;",
                     body(sources, decode, "decode_op"), "BSWAP aliased source operand")
    bridge.get_match(r"case X86_SIZE_y:\s*\*ot = s->dflag == MO_16 \? MO_32 : s->dflag;\s*return true;",
                     body(sources, decode, "decode_op_size"), "BSWAP width selection")
    bridge.get_match(r"case X86_TYPE_LoBits:\s*op->n = \(b & 7\) \| REX_B\(s\);\s*op->unit = X86_OP_INT;",
                     body(sources, decode, "decode_op"), "IA-32 BSWAP opcode register")
    bridge.get_match(r"tcg_gen_bswap32_tl\(s->T0, s->T0, TCG_BSWAP_OZ\);\s*$",
                     body(sources, emitter, "gen_BSWAP"), "IA-32 BSWAP generic publication")
    bridge.get_match(r"^#define tcg_gen_bswap32_tl\s+tcg_gen_bswap32_i64$",
                     sources["include/tcg/tcg-op.h"], "64-bit emulator TCG value with target-long BSWAP")
    bridge.get_match(r"if \(tcg_op_supported\(INDEX_op_bswap32, TCG_TYPE_I64, 0\)\) \{\s*"
                     r"tcg_gen_op3i_i64\(INDEX_op_bswap32, ret, arg, flags\);",
                     body(sources, tcg, "tcg_gen_bswap32_i64"), "native generic BSWAP opcode")
    require_same(body(sources, decode, "decode_0F"),
                 "*b = x86_ldub_code(env, s); *entry = opcodes_0F[*b];",
                 "BSWAP fetches the second-byte opcode")
    bridge.get_match(r"TCG_BSWAP_OZ = 2,", sources["include/tcg/tcg.h"],
                     "BSWAP32 generic IR zero-extends its destination")
    bridge.get_match(r"case MO_32:\s*dest = dest \? dest : cpu_regs\[reg\];"
                     r"\s*#if TARGET_LONG_BITS == 64\s*tcg_gen_ext32u_tl\(dest, t0\);",
                     body(sources, "target/i386/tcg/translate.c", "gen_op_deposit_reg_v"),
                     "BSWAP destination writes a zero-extended GPR")
    fallback = bridge.get_match(
        r"TCGv_i64 t2 = tcg_constant_i64\((0x[0-9a-f]+)\);\s*"
        r"tcg_gen_shri_i64\(t0, arg, (\d+)\);\s*tcg_gen_and_i64\(t1, arg, t2\);\s*"
        r"tcg_gen_and_i64\(t0, t0, t2\);\s*tcg_gen_shli_i64\(t1, t1, (\d+)\);\s*"
        r"tcg_gen_or_i64\(ret, t0, t1\);\s*tcg_gen_shli_i64\(t1, ret, (\d+)\);\s*"
        r"tcg_gen_shri_i64\(t0, ret, (\d+)\);\s*if \(flags & TCG_BSWAP_OS\)\s*\{[^}]+\}"
        r" else \{\s*tcg_gen_shri_i64\(t1, t1, (\d+)\);\s*\}\s*tcg_gen_or_i64\(ret, t0, t1\);",
        body(sources, tcg, "tcg_gen_bswap32_i64"), "BSWAP generic data fallback").groups()
    mask, down, up, half_up, half_down, finish = fallback
    yield "uint8_t cBswapForm(uint8_t primary, uint8_t opcode) {"
    for row in rows:
        yield f"    if (primary == {primary} && opcode == 0x{row}) return 8 | (opcode & 7);"
    yield "    return 0; }"
    pair = f"(((word >> {down}) & {mask}ULL) | ((word & {mask}ULL) << {up}))"
    yield f"""uint64_t cBswapFallback(uint64_t word) {{
    return ({pair} >> {half_down}) | (({pair} << {half_up}) >> {finish});
}}
"""
