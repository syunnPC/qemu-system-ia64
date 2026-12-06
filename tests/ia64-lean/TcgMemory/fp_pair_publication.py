# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the FP pair bank checks and wide/packed load dispatch to generic TCG."""

from pathlib import Path

from Decode.check import get_match
from Integer.check import cases, compact, function, require, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed


OPCODES = ("LDFPS", "LDFPD", "LDFP8")
BODIES = {
    "target/ia64/translate/gen-memory.c": {
        "ia64_gen_fp_load_pair": "02ad3330e57d3ab7e0e2a1a4664f75252d098535f5d5acd5442ef7b9121dd94f",
        "ia64_gen_fp_load_pair_value": "196c7006383fc4be396e8da1465b481f0d00c408734700833a81144dec0c9d82",
        "ia64_fp_load_pair_size": "7623bad12dc6aac6e75856a33e0aa6d48c3e9dcfef471b4d2dd98b6385c59751",
        "ia64_gen_check_fp_load_pair_alignment": "99eca96f46e000498a42b1d25efecac95501713cb92fd9c8890e7ec1cf43976b",
        "ia64_gen_fp_load_pair_nat_set": "a779e481888d2b7d480c7eb0a8c5ca1285235ca17a12bfbdb88d9fc49a6f1d34",
        "ia64_gen_fp_load_pair_advanced_fail_value": "b3e4454bef43a6139f9b1e325b977ea15d6ccc9fc259662359a448582777822a",
        "ia64_gen_fp_load_pair_base_update": "de1e8c472475ba66d2428dfbc613de7692cc2a215b2db78ea398f636a84b3db4",
    },
    "target/ia64/translate/translate.c": {
        "ia64_gen_check_fp_pair_bank": "a232a426f3fac170472735b1a4b57e81015ce778234b4ea6ff124955d27ec9dd",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_ld8u_i32": "0cb01ef5246a31fcb83d2d7c467e01f1dc47b731e232793a8703b26256ae9881",
        "tcg_gen_extract_i32": "d1dbfe1fdc1a39a63bc007cc1672e6b41f061afd61dd8a786d033278f6ec8a59",
        "tcg_gen_andi_i32": "ccb4ceab52b26a8a7260bc998325d896b7ee3346f98190d9b90f89b9aa64b2ff",
        "tcg_gen_brcondi_i32": "297f55d0ccb1d80e7221828feaaabf7fed0d4f9522307dec858b21757e0b8dc7",
    },
}


def generate(root):
    for path, functions in BODIES.items():
        source = load(root, path)
        for name, digest in functions.items():
            fixed(source, name, digest)
    source = load(root, "target/ia64/translate/gen-memory.c")
    dispatch = cases(switches(function(stripped(source), "ia64_gen_memory"))[0][2])
    for opcode in OPCODES:
        require(compact(dispatch[opcode]) == "ia64_gen_fp_load_pair(ctx,insn);break;",
                f"changed pair load dispatch for {opcode}")
    cpu = load(root, "target/ia64/cpu.h")
    get_match(r"^    IA64_FR_ROTATING_BASE = 32,$", cpu, "rotating FP partition")
    return Path(__file__).with_name("FpPairLoadSlot.lean.inc").read_text(encoding="utf-8")
