# SPDX-License-Identifier: GPL-2.0-or-later
"""Recover register-register MOV rows from the actual primary opcode table."""

import re

import check as bridge


def projections(sources):
    path = "target/i386/tcg/decode-new.c.inc"
    table = bridge.get_match(r"static const X86OpEntry opcodes_root\[256\]\s*=\s*\{(.*?)\n\};",
                             sources[path], "MOV register primary opcode table")[1]
    rows = re.findall(r"\[(0x8[89aAbB])\]\s*=\s*X86_OP_ENTRYwr\(MOV,\s*([EG]),([bv]),\s*([EG]),\3\)",
                      table)
    if len(rows) != 4:
        raise ValueError("Incomplete MOV register primary table")
    values = {"G": "((modrm >> 3) & 7)", "E": "(modrm & 7)"}
    yield "uint16_t cMovRegForm(uint8_t raw, uint8_t modrm, bool code32, bool override, bool locked) {"
    yield "    if ((modrm >> 6) != 3) return 0;"
    for byte, dst, width, src in rows:
        bits = {"b": "0", "v": "(code32 ^ override ? 2 : 1)"}[width]
        yield (f"    if (raw == {byte}) return ((uint16_t)locked << 9) | 256 | ((uint16_t){bits} << 6)"
               f" | ({values[dst]} << 3) | {values[src]};")
    yield "    return 0; }"
