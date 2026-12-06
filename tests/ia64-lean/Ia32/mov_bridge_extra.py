# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the admitted legacy MOV sequence to generic typed IA-32 bridge calls."""

from pathlib import Path

import check as bridge
from lea_extra import lifecycle_wrappers
from SlotControl import generic_tail


HELPERS = ("alat_ensure_exclusive", "ia32_code_fetch_check",
           "ia32_check_disabled_fp", "ia32_complete_instruction", "ia32_segment_access",
           "ia32_instruction_intercept")


def validate(sources, body, require_same):
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    translate = "target/i386/tcg/translate.c"
    decode = "target/i386/tcg/decode-new.c.inc"
    tcg = "tcg/tcg-op.c"
    fetch = bridge.macro(adapter, r"X86_GEN_CODE_FETCH_CHECK\(s\)")
    require_same(fetch.split(")", 1)[1], """
        do { gen_helper_alat_ensure_exclusive(tcg_env);
             gen_helper_ia32_code_fetch_check(tcg_env); } while (0)
    """, "IA-32 code-fetch helper order")
    bridge.get_match(r"X86_GEN_CODE_FETCH_CHECK\(dc\);.*?case 0:\s*disas_insn\(dc, cpu\);",
                     body(sources, translate, "i386_tr_translate_insn"), "pre-decode fetch calls")
    bridge.get_match(r"X86_GEN_DISABLED_FP_CHECK\(s, &decode\);\s*"
                     r"X86_GEN_PENDING_FP_CHECK\(s, &decode\);.*?\bgen_load\(s, &decode, 1, s->T0\);"
                     r".*?\bgen_writeback\(s, &decode, 0, s->T0\);"
                     r".*?X86_AFTER_INSN_WRITEBACK\(s, &decode\);",
                     body(sources, decode, "disas_insn"),
                     "admitted IA-32 check, data, and completion publication order")
    require_same(body(sources, translate, "gen_update_cc_op"), """
        if (s->cc_op_dirty) {
            tcg_gen_movi_i32(cpu_cc_op, s->cc_op);
            s->cc_op_dirty = false;
        }""", "pending condition-code discriminator publication")
    require_same(body(sources, tcg, "tcg_gen_movi_i32"),
                 "tcg_gen_mov_i32(ret, tcg_constant_i32(arg));", "i32 immediate publication")
    require_same(body(sources, tcg, "tcg_gen_mov_i32"),
                 "if (ret != arg) { tcg_gen_op2_i32(INDEX_op_mov, ret, arg); }", "i32 move publication")


def generate(root):
    artifact = Path(__file__).with_name("MovImmediateBridge.lean.inc")
    return "\n".join([generic_tail.generate(root, extra_helpers=HELPERS),
                      lifecycle_wrappers(root),
                      artifact.read_text(encoding="utf-8"),
                      artifact.with_name("MovMemory.lean.inc").read_text(encoding="utf-8"),
                      artifact.with_name("LeaFault.lean.inc").read_text(encoding="utf-8"),
                      artifact.with_name("LeaLifecycleIR.lean.inc").read_text(encoding="utf-8"),
                      artifact.with_name("LeaPublishFull.lean.inc").read_text(encoding="utf-8"),
                      artifact.with_name("LeaInstruction.lean.inc").read_text(encoding="utf-8"),
                      artifact.with_name("DirectionFlagFamily.lean.inc").read_text(encoding="utf-8")])
