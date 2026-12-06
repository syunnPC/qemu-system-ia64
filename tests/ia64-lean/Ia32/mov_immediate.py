# SPDX-License-Identifier: GPL-2.0-or-later
"""Project the shared legacy B0–BF MOV register-immediate path."""

from hashlib import sha256
import re

import check as bridge


def projections(sources, body, require_same):
    decode_path = "target/i386/tcg/decode-new.c.inc"
    emit = "target/i386/tcg/emit.c.inc"
    translate = "target/i386/tcg/translate.c"
    tcg = "tcg/tcg-op.c"
    decode = sources[decode_path]
    bridge.get_match(r"^TARGET_LONG_BITS=64$", sources["configs/targets/ia64-softmmu.mak"],
                     "IA-64 shared translator target-long width")
    bridge.get_match(r"^#define CODE32\(S\) \(\(\(S\)->flags & HF_CS32_MASK\) != 0\)$",
                     sources[translate], "legacy default operand-size flag")
    table = bridge.get_match(r"static const X86OpEntry opcodes_root\[256\]\s*=\s*\{(.*?)\n\};",
                             decode, "primary MOV table")[1]
    entry = bridge.macro(decode, r"X86_OP_ENTRYwr\(op, op0, s0, op1, s1, \.\.\.\)")
    require_same(entry.split(")", 1)[1], "X86_OP_ENTRY3(op, op0, s0, op1, s1, None, None, ## __VA_ARGS__)",
                 "MOV destination, first source, and absent second source")
    require_same(body(sources, emit, "gen_MOV"), "", "MOV has no additional operations")
    selection = body(sources, decode_path, "decode_op")
    register = bridge.get_match(
        r"case X86_TYPE_LoBits:\s*op->n = \((b & \d+)\) \| REX_B\(s\);\s*op->unit = X86_OP_INT;",
        selection, "MOV opcode register")[1].replace("b", "raw")
    bridge.get_match(r"#else\s*#define REX_PREFIX\(S\)\s+false.*?^#define REX_B\(S\)\s+0$",
                     sources[translate], "legacy REX.B")
    bridge.get_match(
        r"case X86_TYPE_I:[^\n]*\s*case X86_TYPE_J:[^\n]*\s*"
        r"op->unit = X86_OP_IMM;\s*decode->immediate = op->imm = insn_get_signed\(env, s, op->ot\);",
        selection, "MOV signed immediate fetch")
    yield "uint8_t cMovImmediateSize(uint8_t width) {"
    for selector, (width, load) in enumerate(((8, "ldub"), (16, "lduw"), (32, "ldl"))):
        loader = f"x86_{load}_code"
        bridge.get_match(
            rf"case MO_{width}:\s*ret = \(int{width}_t\) {loader}\(env, s\);\s*break;",
            body(sources, decode_path, "insn_get_signed"), f"MOV {width}-bit immediate fetch")
        count = bridge.get_match(
            r"advance_pc\(env, s, (\d+)\)", body(sources, decode_path, loader),
            f"MOV {width}-bit immediate byte count")[1]
        yield f"  if (width == {selector}) return {count};"
    yield "  return 0; }"
    sizes = body(sources, decode_path, "decode_op_size")
    for token, size in (("b", "MO_8"), ("v", "s->dflag")):
        bridge.get_match(rf"case X86_SIZE_{token}:\s*\*ot = {re.escape(size)};\s*return true;",
                         sizes, f"MOV {token} decoding width")
    tcg_header = sources["include/tcg/tcg-op.h"]
    for op in ("movi", "deposit", "ext32u"):
        bridge.get_match(rf"^#define tcg_gen_{op}_tl\s+tcg_gen_{op}_i64$", tcg_header,
                         f"MOV {op} generic wrapper")
    for name, code in (
        ("tcg_gen_movi_i64", "tcg_gen_mov_i64(ret, tcg_constant_i64(arg));"),
        ("tcg_gen_ext32u_i64", "tcg_gen_extract_i64(ret, arg, 0, 32);"),
    ):
        require_same(body(sources, tcg, name), code, name)
    for name, digest in TCG_BODIES.items():
        if sha256(re.sub(r"\s+", "", body(sources, tcg, name)).encode()).hexdigest() != digest:
            raise ValueError(f"MOV generic publication changed in {name}")
    rows = re.findall(r"\[(0x[\dA-Fa-f]+)\]\s*=\s*X86_OP_ENTRY(?:3|wr)"
                      r"\(MOV,\s*LoBits,([bv]),\s*I,\2(?:,\s*None,\s*None)?\)", table)
    if len(rows) != 16:
        raise ValueError("Expected 16 MOV register-immediate opcodes")
    yield "uint16_t cMovImmediateForm(uint8_t raw, bool code32, bool override, bool locked) {"
    for code, operand in rows:
        width = "0" if operand == "b" else "(code32 ^ override ? 2 : 1)"
        yield f"  if (raw == {code}) return 64 | (locked << 7) | ({width} << 3) | ({register});"
    yield "  return 0; }"


TCG_BODIES = {
    "tcg_gen_mov_i64": "4e1f97f6a105fbe2fb73f2ebac8d6489dcac5c67906a4addd7cba9ed67a55810",
    "tcg_gen_deposit_i64": "f141d4ab803e301dfe6aa18f5330effb51728855fb0b66bda3e96e249ff7e587",
    "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
    "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
}
