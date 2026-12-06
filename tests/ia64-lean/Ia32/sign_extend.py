# SPDX-License-Identifier: GPL-2.0-or-later
"""Project the implicit-register sign extension instructions at opcodes 98 and 99."""


from check import get_match, macro

DECODE = "target/i386/tcg/decode-new.c.inc"
EMIT = "target/i386/tcg/emit.c.inc"
TCG = "tcg/tcg-op.c"
EXT = "tcg/tcg-op-ldst.c"


def projections(sources, body, require_same):
    decode = sources[DECODE]
    root = get_match(r"static const X86OpEntry opcodes_root\[256\]\s*=\s*\{(.*?)\n\};",
                     decode, "sign extension primary opcode map")[1]
    cbw, acc = get_match(r"\[(0x[\da-f]+)\]\s*=\s*X86_OP_ENTRY1\(CBW,\s*([0-7]),v\)",
                         root, "CBW/CWDE opcode and accumulator").groups()
    cwd, high, low = get_match(r"\[(0x[\da-f]+)\]\s*=\s*X86_OP_ENTRYwr\(CWD,\s*([0-7]),v,\s*([0-7]),v\)",
                              root, "CWD/CDQ opcode and register pair").groups()

    entry = macro(decode, r"X86_OP_ENTRYwr\(op, op0, s0, op1, s1, \.\.\.\)")
    require_same(entry.split(")", 1)[1],
                 "X86_OP_ENTRY3(op, op0, s0, op1, s1, None, None, ## __VA_ARGS__)",
                 "CWD/CDQ destination then source")
    get_match(r"case X86_TYPE_2op:\s*\*op = decode->op\[0\];\s*break;",
              body(sources, DECODE, "decode_op"), "CBW/CWDE implicit source alias")
    get_match(r"case X86_TYPE_0 \.\.\. X86_TYPE_7:\s*op->n = type - X86_TYPE_0;\s*op->unit = X86_OP_INT;\s*break;",
              body(sources, DECODE, "decode_op"), "sign-extension implicit register operand")
    get_match(r"case X86_SIZE_v:\s*\*ot = s->dflag;\s*return true;",
              body(sources, DECODE, "decode_op_size"), "sign-extension operand size")
    subtract, = get_match(
        r"MemOp src_ot = decode->op\[0\]\.ot - (\d+);\s*tcg_gen_ext_tl\(s->T0, s->T0, src_ot \| MO_SIGN\);\s*\Z",
        body(sources, EMIT, "gen_CBW"), "CBW/CWDE signed source size").groups()
    byte, offset, length = get_match(
        r"int shift = (\d+) << decode->op\[0\]\.ot;\s*tcg_gen_sextract_tl\(s->T0, s->T0, shift - (\d+), (\d+)\);\s*\Z",
        body(sources, EMIT, "gen_CWD"), "CWD/CDQ sign extraction").groups()
    for op in ("ext", "sextract"):
        get_match(rf"(?m)^#define tcg_gen_{op}_tl\s+tcg_gen_{op}_i64$",
                  sources["include/tcg/tcg-op.h"], f"64-bit generic {op} emission")
    for suffix, width in (("B", 8), ("W", 16)):
        get_match(rf"case MO_S{suffix}:\s*tcg_gen_ext{width}s_i64\(ret, val\);\s*break;",
                  body(sources, EXT, "tcg_gen_ext_i64"), f"signed scalar extension of {width}-bit source")
        require_same(body(sources, TCG, f"tcg_gen_ext{width}s_i64"),
                     f"tcg_gen_sextract_i64(ret, arg, 0, {width});",
                     f"generic signed extension of {width}-bit source")
    get_match(
        r"if \(TCG_TARGET_sextract_valid\(TCG_TYPE_I64, ofs, len\)\) \{\s*"
        r"tcg_gen_op4ii_i64\(INDEX_op_sextract, ret, arg, ofs, len\);\s*return;\s*\}\s*"
        r"if \(TCG_TARGET_sextract_valid\(TCG_TYPE_I64, 0, ofs \+ len\)\) \{\s*"
        r"tcg_gen_op4ii_i64\(INDEX_op_sextract, ret, arg, 0, ofs \+ len\);\s*"
        r"tcg_gen_sari_i64\(ret, ret, ofs\);\s*return;\s*\}\s*"
        r"if \(TCG_TARGET_sextract_valid\(TCG_TYPE_I64, 0, len\)\) \{\s*"
        r"tcg_gen_shri_i64\(ret, arg, ofs\);\s*tcg_gen_op4ii_i64\(INDEX_op_sextract, ret, ret, 0, len\);"
        r"\s*return;\s*\}\s*tcg_gen_shli_i64\(ret, arg, 64 - len - ofs\);\s*"
        r"tcg_gen_sari_i64\(ret, ret, 64 - len\);\s*\Z",
        body(sources, TCG, "tcg_gen_sextract_i64"), "generic sign extraction alternatives")

    for name in ("MO_16", "MO_32"):
        value = get_match(rf"\b{name}\s*=\s*(\d+),", sources["include/exec/memop.h"], name)[1]
        yield f"#define {name} {value}"
    yield f"""
uint16_t cSignExtendForm(uint8_t raw, bool wide) {{
    uint16_t ot = wide ? MO_32 : MO_16;
    if (raw == {cbw}) {{
        return 0x100 | (ot << 6) | ({acc} << 3) | {acc};
    }}
    if (raw == {cwd}) {{
        return 0x200 | (ot << 6) | ({high} << 3) | {low};
    }}
    return 0;
}}
uint8_t cSignExtendLength(bool split, bool wide) {{
    unsigned ot = wide ? MO_32 : MO_16;
    return split ? {length} : {byte} << (ot - {subtract});
}}
uint8_t cSignExtendOffset(bool split, bool wide) {{
    unsigned ot = wide ? MO_32 : MO_16;
    return split ? ({byte} << ot) - {offset} : 0;
}}
"""
