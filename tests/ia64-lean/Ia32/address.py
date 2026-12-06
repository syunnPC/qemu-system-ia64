# SPDX-License-Identifier: GPL-2.0-or-later
"""Source-bound scalar effective and segmented address arithmetic."""

import re

import check as bridge


def projections(sources, body):
    translate = "target/i386/tcg/translate.c"
    emitter = "target/i386/tcg/emit.c.inc"
    bridge.get_match(
        r"ea = gen_lea_modrm_1\(s, \*mem, decode->e.vex_class == 12\);\s*"
        r"if \(decode->e.special == X86_SPECIAL_BitTest\) \{[^}]+}\s*"
        r"gen_lea_v_seg\(s, ea, mem->def_seg, s->override\);",
        body(sources, emitter, "gen_lea_modrm"), "scalar ModRM effective address passes to segmentation"
    )
    addr = body(sources, translate, "gen_lea_modrm_1")
    bridge.get_match(
        r"if \(a.index >= 0 && !is_vsib\) \{\s*if \(a.scale == 0\) \{\s*ea = cpu_regs\[a.index\];\s*}"
        r" else \{\s*tcg_gen_shli_tl\(s->A0, cpu_regs\[a.index\], a.scale\);\s*ea = s->A0;\s*}\s*"
        r"if \(a.base >= 0\) \{\s*tcg_gen_add_tl\(s->A0, ea, cpu_regs\[a.base\]\);\s*ea = s->A0;\s*}\s*}"
        r" else if \(a.base >= 0\) \{\s*ea = cpu_regs\[a.base\];\s*}",
        addr, "scalar address base plus scaled index"
    )
    bridge.get_match(
        r"if \(!ea\) \{\s*if \(tb_cflags\(s->base.tb\) & CF_PCREL && a.base == -2\) \{"
        r"[^}]+}\s*else \{\s*tcg_gen_movi_tl\(s->A0, a.disp\);\s*}\s*ea = s->A0;\s*}"
        r" else if \(a.disp != 0\) \{\s*tcg_gen_addi_tl\(s->A0, ea, a.disp\);\s*ea = s->A0;\s*}",
        addr, "displacement for scalar non-PC-relative address"
    )
    seg = body(sources, translate, "gen_lea_v_seg_dest")
    has_base = bridge.get_match(
        r"^\s*int easize;\s*bool has_base;\s*if \(ovr_seg < 0\) \{\s*ovr_seg = def_seg;\s*}\s*"
        r"s->mem_seg = ovr_seg;\s*has_base = ([^;]+);\s*easize = CODE64\(s\) \? MO_64 : MO_32;\s*"
        r"if \(has_base\) \{\s*if \(aflag < easize\) \{\s*"
        r"tcg_gen_ext_tl\(dest, a0, aflag\);\s*a0 = dest;\s*}\s*"
        r"tcg_gen_add_tl\(dest, a0, cpu_seg_base\[ovr_seg\]\);\s*a0 = dest;\s*}"
        r" else \{\s*easize = aflag;\s*}\s*tcg_gen_ext_tl\(dest, a0, easize\);\s*$",
        seg, "legacy linear address wraps after adding segment base"
    )[1].replace("ovr_seg", "segment").replace("ADDSEG(s)", "addseg").replace("CODE64(s)", "false")
    for register in ("CS", "FS"):
        name = f"R_{register}"
        yield f"#define {name} " + bridge.get_match(rf"\b{name}\s*=\s*(\d+),",
                                                    sources["target/i386/cpu.h"], name)[1]
    preflight = body(sources, "target/ia64/ia32/excp_helper.c", "ia64_ia32_check_segment_access")
    offset = bridge.expression(preflight, "offset").replace("cache->base", "segment_base")
    last = bridge.expression(preflight, "last")
    yield f"""
bool cAddressAddsBase(int8_t segment, bool addseg) {{ return {has_base}; }}
uint64_t cAddressSum(uint64_t base, uint64_t index, uint8_t scale, uint64_t displacement) {{
    return (index << scale) + base + displacement;
}}
uint32_t cLinearAddr16(uint64_t segment_base, uint64_t offset) {{
    return (uint32_t)(segment_base + (uint16_t)offset);
}}
uint32_t cLinearAddr32(uint64_t segment_base, uint64_t offset) {{
    return (uint32_t)(segment_base + offset);
}}
uint32_t cUnsegmentedOffset(uint32_t linear, uint64_t segment_base) {{
    return {offset};
}}
uint32_t cLastOffset(uint32_t offset, uint32_t size) {{ return {last}; }}
"""


def modrm_address_projections(sources, body):
    translate = sources["target/i386/tcg/translate.c"]
    bridge.get_match(r"#if !defined\(TARGET_X86_64\)\s*#define CODE64\(S\) false", translate,
                     "legacy address formation excludes RIP-relative decode")
    bridge.get_match(
        r"#else\s*#define REX_PREFIX\(S\)\s+false\s*#define REX_W\(S\)\s+false\s*"
        r"#define REX_R\(S\)\s+0\s*#define REX_X\(S\)\s+0\s*#define REX_B\(S\)\s+0",
        translate, "legacy address base/index extension")
    decoder = sources["target/i386/tcg/decode-new.c.inc"]
    bridge.get_match(r"if \(CODE32\(s\) \^ \(\(s->prefix & PREFIX_ADR\) != 0\)\) \{"
                     r"\s*s->aflag = MO_32;\s*}\s*else \{\s*s->aflag = MO_16;", decoder,
                     "0x67 address-size override")
    modrm = body(sources, "target/i386/tcg/decode-new.c.inc", "decode_modrm")
    declarations, switch = bridge.get_match(
        r"int modrm = get_modrm\(s, env\);\s*(int mod = .*?)\s*bool is_vsib = decode->e.vex_class == 12;"
        r"(.*?)\s*op->has_ea = true;\s*op->n = -1;\s*decode->mem = \(AddressParts\)"
        r"\{ def_seg, base, index, scale, disp \};\s*$",
        modrm, "legacy ModRM address fields"
    ).groups()
    switch = re.sub(r"if \(mod == 3\) \{\s*op->n = rm;\s*"
                    r"if \(op->unit != X86_OP_MMX\) \{\s*op->n \|= REX_B\(s\);\s*}"
                    r"\s*return;\s*}", "if (mod == 3) return 0;", switch)
    # The projected family uses no VSIB, RIP-relative route, or POP stack adjustment.
    switch = re.sub(r"if \(CODE64\(s\) && sib == -1\) \{[^}]*}", "", switch)
    switch = re.sub(r"if \(base == R_ESP && s->popl_esp_hack\) \{[^}]*}", "", switch)
    switch = switch.replace(" && !is_vsib", "").replace(" | REX_B(s)", "").replace(" | REX_X(s)", "")
    switch = switch.replace("switch (s->aflag)", "switch ((uint8_t)address32)").replace("case MO_64:", "")
    switch = switch.replace("case MO_32:", "case 1:").replace("case MO_16:", "case 0:")
    switch = switch.replace("target_ulong", "uint64_t").replace("g_assert_not_reached();", "return 0;")
    switch = switch.replace("sib = x86_ldub_code(env, s);", "sib = sib_byte; consumed = 1;")
    for code, width in (("b", 1), ("w", 2), ("l", 4)):
        switch = re.sub(rf"disp = (\(int\d+_t\))?\s*x86_ldu?{code}_code\(env, s\);",
                        lambda m: f"disp = {m[1] or ''}(uint{width * 8}_t)displacement; consumed = consumed + {width};",
                        switch)
    cpu = sources["target/i386/cpu.h"]
    for register in ("DS", "SS", "EBX", "EBP", "ESI", "EDI", "ESP"):
        name = f"R_{register}"
        yield f"#define {name} " + bridge.get_match(rf"\b{name}\s*=\s*(\d+),", cpu, name)[1]
    yield f"""
uint64_t cAddressParts(uint8_t modrm, uint8_t sib_byte, uint32_t displacement, bool address32) {{
    {declarations}
    unsigned consumed = 0;
    {switch}
    return (uint32_t)disp | 1ULL << 32 | ((uint64_t)def_seg << 33) |
           ((uint64_t)(base & 15) << 36) | ((uint64_t)(index & 15) << 40) |
           ((uint64_t)scale << 44) | ((uint64_t)consumed << 46);
}}
"""
