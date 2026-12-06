# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind scalar MOV memory request flags and segment-check placement."""

import re
from pathlib import Path

import check as bridge
from TcgMemory import scalar_publication


def projections(sources, body, require_same):
    x86 = "target/i386/tcg/translate.c"
    emit = "target/i386/tcg/emit.c.inc"
    decode = "target/i386/tcg/decode-new.c.inc"
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    for operation, rw in (("ld", "READ"), ("st", "WRITE")):
        require_same(body(sources, x86, f"gen_op_{operation}_v"), f"""
            if (s->mem_seg >= 0) {{
                X86_GEN_SEGMENT_ACCESS_CHECK(s, a0, s->mem_seg,
                                             1 << (idx & MO_SIZE),
                                             X86_SEG_ACCESS_{rw});
            }}
            tcg_gen_qemu_{operation}_tl(t0, a0, s->mem_index,
                                  idx | MO_LE | X86_MEMOP_ALIGNMENT(s, idx));
        """, f"MOV nested {rw} preflight and QEMU memory request")
        bridge.get_match(rf"^#define tcg_gen_qemu_{operation}_tl\s+tcg_gen_qemu_{operation}_i64$",
                         sources["include/tcg/tcg-op.h"], f"MOV generic {rw} request width")
    bridge.get_match(r"if \(op->has_ea\) \{\s*gen_op_st_v\(s, op->ot, v, s->A0\);",
                     body(sources, emit, "gen_writeback"), "MOV memory writeback")
    bridge.get_match(r"} else \{\s*gen_op_ld_v\(s, op->ot, v, s->A0\);",
                     body(sources, emit, "gen_load"), "MOV unsigned memory read")
    require_same(bridge.macro(adapter, r"X86_MEMOP_ALIGNMENT\(s, memop\)"),
                 "#define X86_MEMOP_ALIGNMENT(s, memop) MO_UNALN", "MOV guest access alignment")
    macro = bridge.macro(adapter, r"X86_GEN_SEGMENT_ACCESS_CHECK\(s, addr, seg, size, access\)")
    require_same(macro.split(")", 1)[1], """
        do { gen_helper_ia32_segment_access(tcg_env, (addr), tcg_constant_i32(seg),
                  tcg_constant_i32(size), tcg_constant_i32(access)); } while (0)
    """, "MOV typed segment access request")
    bridge.get_match(r"X86_GEN_SEGMENT_ACCESS_CHECK\(s, s->A0, s->mem_seg,\s*size, access\);"
                     r".*?gen_load\(s, &decode, 1, s->T0\);"
                     r".*?gen_writeback\(s, &decode, 0, s->T0\);",
                     body(sources, decode, "disas_insn"), "MOV outer segment check before the realized data access")
    table = bridge.get_match(r"static const X86OpEntry opcodes_root\[256\]\s*=\s*\{(.*?)\n\};",
                             sources[decode], "primary MOV memory opcode table")[1]
    rows = re.findall(r"\[(0x8[89aAbB])\]\s*=\s*X86_OP_ENTRYwr\(MOV,\s*([EG]),([bv]),\s*([EG]),\3\)", table)
    if len(rows) != 4 or any({dst, src} != {"E", "G"} for _, dst, _, src in rows):
        raise ValueError("Incomplete primary MOV memory forms")
    absolute = re.findall(
        r"\[(0x[aA][0-3])\]\s*=\s*X86_OP_ENTRY3\(MOV,\s*([O0]),([bv]),\s*([O0]),\3,\s*None,\s*None\)",
        table)
    if len(absolute) != 4 or any({dst, src} != {"O", "0"} for _, dst, _, src in absolute):
        raise ValueError("Incomplete accumulator/moffs MOV forms")
    bridge.get_match(
        r"case X86_TYPE_O:\s*op->unit = X86_OP_INT;\s*op->has_ea = true;\s*op->n = -1;\s*"
        r"decode->mem = \(AddressParts\) \{\s*\.def_seg = R_DS,\s*\.base = -1,\s*\.index = -1,\s*"
        r"\.disp = insn_get_addr\(env, s, s->aflag\)\s*\};",
        body(sources, decode, "decode_op"), "moffs decodes a DS-default address without a base or index")
    yield "uint16_t cMovMemForm(uint8_t raw, uint8_t modrm, bool code32, bool override, bool locked) {"
    for byte, _, width, source in absolute:
        size = ("(code32 ^ override ? 2 : 1)" if width == "v" else "0")
        load = int(source == "O")
        yield (f"    if (raw == {byte}) return ((uint16_t)locked << 7) | ({load} << 6)"
               f" | 32 | ({size} << 3);")
    yield "    if ((modrm >> 6) == 3) return 0;"
    for byte, _, width, source in rows:
        size = ("(code32 ^ override ? 2 : 1)" if width == "v" else "0")
        load = int(source == "E")
        yield (f"    if (raw == {byte}) return ((uint16_t)locked << 7) | ({load} << 6)"
               f" | 32 | ({size} << 3) | ((modrm >> 3) & 7);")
    yield "    return 0; }"


def generate(root):
    memory = Path(__file__).resolve().parent.parent / "TcgMemory"
    spec = (memory / "Spec.lean").read_text(encoding="utf-8")
    # Reuse the word and width declarations of the common publisher in the
    # standalone IA-32 generated module, without its unrelated state model.
    declarations = spec.split("namespace TcgMemory\n", 1)[1].split("\nstructure Registers", 1)[0]
    local = Path(__file__).with_name("MovMemoryPublication.lean.inc")
    return "\n".join(["namespace TcgMemory", declarations, "end TcgMemory",
                       scalar_publication.generate(root), local.read_text(encoding="utf-8"),
                       local.with_name("MovMemoryAddress.lean.inc").read_text(encoding="utf-8")])
