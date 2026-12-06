# SPDX-License-Identifier: GPL-2.0-or-later
"""Source projection of IA-64 TCG block cflags creation and overrides."""

import re

import check as bridge


SOURCES = (
    "accel/tcg/cpu-exec-common.c",
    "accel/tcg/cpu-exec.c",
    "accel/tcg/tb-maint.c",
    "accel/tcg/tcg-accel-ops.c",
    "accel/tcg/translate-all.c",
    "accel/tcg/translator.c",
    "accel/tcg/watchpoint.c",
    "hw/core/cpu-common.c",
    "include/exec/translation-block.h",
    "include/tcg/tcg.h",
    "target/ia64/meson.build",
)


def no_unknown_writes(source, path, field, assignments, require_same):
    observed = tuple(re.findall(rf"(?:->|\.){field}\s*(?:\|=|=(?!=))\s*([^;]+);", source))
    if len(observed) != len(assignments):
        raise ValueError(f"Unexpected {field} write in {path}")
    for found, expected in zip(observed, assignments):
        require_same(found, expected, f"{path} {field} producer")


def projections(sources, body, require_same):
    common = "accel/tcg/cpu-exec-common.c"
    accel = "accel/tcg/tcg-accel-ops.c"
    execution = "accel/tcg/cpu-exec.c"
    for path, values in (
        (execution, ("(curr_cflags(cpu) & ~CF_USE_ICOUNT) | CF_NOIRQ | 1",
                     "(tb->cflags & ~CF_COUNT_MASK) | insns_left", "-1")),
        ("accel/tcg/tb-maint.c", ("1 | CF_NOIRQ | curr_cflags(cpu)",) * 2),
        ("accel/tcg/translate-all.c", ("curr_cflags(cpu) | CF_MEMI_ONLY | CF_NOIRQ | n",)),
        ("accel/tcg/watchpoint.c", ("1 | CF_NOIRQ | curr_cflags(cpu)",) * 2),
        ("hw/core/cpu-common.c", ("-1",)),
    ):
        no_unknown_writes(sources[path], path, "cflags_next_tb", values, require_same)
    bridge.get_match(r"\*cflags = \(\*cflags & ~CF_COUNT_MASK\) \| CF_NO_GOTO_TB \| CF_BP_PAGE \| 1;",
                     sources[execution], "breakpoint-page cflags override")
    require_same(body(sources, common, "tcg_cflags_set"), "cpu->tcg_cflags |= flags;",
                 "common TB flags use a bitwise accumulation")
    require_same(body(sources, accel, "tcg_cpu_init_cflags"), """
        uint32_t cflags;
        cflags = cpu->cluster_index << CF_CLUSTER_SHIFT;
        cflags |= parallel ? CF_PARALLEL : 0;
        cflags |= icount_enabled() ? CF_USE_ICOUNT : 0;
        tcg_cflags_set(cpu, cflags);
    """, "ordinary IA-64 TB cflags initialization")
    require_same(body(sources, common, "curr_cflags"), """
        uint32_t cflags = cpu->tcg_cflags;
        if (unlikely(cpu->singlestep_enabled)) {
            cflags |= CF_NO_GOTO_TB | CF_NO_GOTO_PTR | CF_SINGLE_STEP | 1;
        } else if (qatomic_read(&one_insn_per_tb)) {
            cflags |= CF_NO_GOTO_TB | 1;
        } else if (qemu_loglevel_mask(CPU_LOG_TB_NOCHAIN)) {
            cflags |= CF_NO_GOTO_TB;
        }
        return cflags;
    """, "ordinary cflags instrumentation masks")
    bridge.get_match(r"if \(s.cflags == -1\) \{\s*s.cflags = curr_cflags\(cpu\);"
                     r"\s*\} else \{\s*cpu->cflags_next_tb = -1;",
                     sources[execution], "cflags_next_tb sentinel is never a TB flag set")
    bridge.get_match(r"assert\(insns_left <= CF_COUNT_MASK\);.*?cflags_next_tb = "
                     r"\(tb->cflags & ~CF_COUNT_MASK\) \| insns_left;",
                     sources[execution], "icount retry keeps the count below control flags")
    bridge.get_match(r"n = 1;.*?io_recompile_replay_branch\(cpu, tb\)\) \{.*?n = 2;\s*\}"
                     r".*?cflags_next_tb = curr_cflags\(cpu\) \| CF_MEMI_ONLY \| CF_NOIRQ \| n;",
                     sources["accel/tcg/translate-all.c"], "I/O replay count is one or two")
    ia64_sources = sources["target/ia64/meson.build"]
    bridge.get_match(r"'\.\./i386/tcg/translate.c',", ia64_sources, "IA-32 shared translator selection")
    if re.search(r"'[^']*i386/(?:tcg/)?cpu\.c'|\btc[gG]_cflags_set\(", ia64_sources):
        raise ValueError("IA-64 build unexpectedly selects the x86 CPU cflags initializer")
    for path in ("target/ia64/cpu.c", "target/i386/tcg/translate.c", "target/i386/tcg/decode-new.c.inc"):
        if re.search(r"\btcg_cflags_set\(|->tcg_cflags\s*(?:\|=|=)", sources[path]):
            raise ValueError(f"New target-specific TB flag initialization in {path}")
    bridge.get_match(
        r"max_insns = s.cflags & CF_COUNT_MASK;\s*if \(max_insns == 0\) \{"
        r"\s*max_insns = TCG_MAX_INSNS;\s*\}\s*QEMU_BUILD_BUG_ON\(CF_COUNT_MASK \+ 1 != TCG_MAX_INSNS\);",
        sources["accel/tcg/translate-all.c"], "bounded instruction count per TB")
    require_same(bridge.macro(sources["include/tcg/tcg.h"], "TCG_MAX_INSNS"),
                 "#define TCG_MAX_INSNS 512", "generic maximum instruction count")
    no_unknown_writes(sources["target/i386/tcg/translate.c"], "target/i386/tcg/translate.c",
                      "pc_save", ("-1", "s->pc", "s->base.pc_next", "dc->base.pc_next"), require_same)
    bridge.get_match(r"dc->jmp_opt = !\(\(cflags & CF_NO_GOTO_TB\) \|\|"
                     r"\s*\(flags & \(HF_RF_MASK \| HF_TF_MASK \| HF_INHIBIT_IRQ_MASK\)\)\);",
                     body(sources, "target/i386/tcg/translate.c", "i386_tr_init_disas_context"),
                     "IA-32 direct-chain entry optimization")
    require_same(body(sources, "accel/tcg/translator.c", "translator_is_same_page"),
                 "return ((addr ^ db->pc_first) & TARGET_PAGE_MASK) == 0;",
                 "TCG same target page")
    for shift in ("HF_INHIBIT_IRQ_SHIFT", "HF_TF_SHIFT", "HF_RF_SHIFT", "HF_RF_MASK"):
        if shift not in ("HF_INHIBIT_IRQ_SHIFT", "HF_TF_SHIFT"):
            yield bridge.macro(sources["target/i386/cpu.h"], shift)
    header = sources["include/exec/translation-block.h"]
    for flag in ("CF_PCREL", "CF_CLUSTER_SHIFT", "CF_NO_GOTO_TB", "CF_NO_GOTO_PTR",
                 "CF_SINGLE_STEP", "CF_MEMI_ONLY", "CF_USE_ICOUNT", "CF_PARALLEL",
                 "CF_NOIRQ", "CF_BP_PAGE", "CF_COUNT_MASK"):
        yield bridge.macro(header, flag)
    yield """
uint32_t cIa32InitialCflags(uint8_t cluster, bool parallel, bool icount) {
    return (uint32_t)cluster << CF_CLUSTER_SHIFT
        | (parallel ? CF_PARALLEL : 0) | (icount ? CF_USE_ICOUNT : 0);
}
uint32_t cIa32CurrentCflags(uint32_t base, bool step, bool one, bool log) {
    if (step) return base | CF_NO_GOTO_TB | CF_NO_GOTO_PTR | CF_SINGLE_STEP | 1;
    if (one) return base | CF_NO_GOTO_TB | 1;
    if (log) return base | CF_NO_GOTO_TB;
    return base;
}
uint32_t cIa32RetryCflags(uint32_t base, uint8_t reason, uint16_t count) {
    if (reason == 0) return (base & ~CF_COUNT_MASK) | CF_NO_GOTO_TB | CF_BP_PAGE | 1;
    if (reason == 1) return (base & ~CF_USE_ICOUNT) | CF_NOIRQ | 1;
    if (reason == 2) return (base & ~CF_COUNT_MASK) | count;
    if (reason == 3) return base | CF_MEMI_ONLY | CF_NOIRQ | count;
    return 1 | CF_NOIRQ | base;
}
bool cIa32PCRelative(uint32_t flags) { return (flags & CF_PCREL) != 0; }
bool cIa32CanChain(uint32_t cflags, uint32_t flags) {
    return !((cflags & CF_NO_GOTO_TB) || (flags & (HF_RF_MASK | HF_TF_MASK | HF_INHIBIT_IRQ_MASK)));
}
bool cIa32SameTBPage(uint64_t start, uint64_t destination) {
    return ((start ^ destination) & ~((1ULL << TARGET_PAGE_BITS) - 1)) == 0;
}
bool cIa32NoGotoTb(uint32_t cflags) { return (cflags & CF_NO_GOTO_TB) != 0; }
bool cIa32NoGotoPtr(uint32_t cflags) { return (cflags & CF_NO_GOTO_PTR) != 0; }
"""
