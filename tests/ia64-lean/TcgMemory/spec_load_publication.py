# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the integer .s and .sa generic TCG streams and helper operands."""

from pathlib import Path

from Decode.check import get_match
from Memory.source import compact, require
from Ordering.check import cases, function, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed


OPCODES = tuple(f"LD{width}{suffix}" for suffix in ("S", "SA") for width in (1, 2, 4, 8))
HELPERS = ("speculative_int_load", "speculative_int_probe", "speculative_int_probe_pa",
           "set_alat_pa")
GEN_MEMORY = "target/ia64/translate/gen-memory.c"
SOURCES = {
    GEN_MEMORY: {
        "ia64_gen_speculative_load": "8bf39fdc56f880b4023242a03976dd0b30666a4ae1cd780c077e0d9147ded0f1",
        "ia64_gen_speculative_int_load": "b628002a86adf05d2ab38d55e4149015d31d777723b75eaae57d4b6db75ea5e8",
        "ia64_gen_speculative_load_probe": "1c98867c98be8a99daca9eb25362598e9fd024a2d65745ebd29fd6a549d66ba1",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_extr_i128_i64": "757613e6bc8a44bd70b5998ef5437cfa41bc03f3125ba1e78643841f8665bb79",
    },
    "tcg/tcg-internal.h": {
        "TCGV128_LOW": "50804e21ac5412d22a790fe55c41ced0e8697b0fde8e05cb75528246fbaf6606",
        "TCGV128_HIGH": "db01d59da9d9259e0c2b1de3575ea0572c595bc7a88c511d132b3ba817600a26",
    },
}


def generate(root):
    for source, bodies in SOURCES.items():
        text = load(root, source)
        for name, digest in bodies.items():
            fixed(text, name, digest)

    (deferred, slow) = ("DEFERRED", "SLOW")
    arch = load(root, "target/ia64/arch/arch.h")
    for label, offset in ((deferred, 1), (slow, 2)):
        get_match(rf"^#define IA64_SPEC_LD_{label}\s+\(UINT64_MAX - {offset}\)$",
                  arch, f"speculative load {label} marker")
    cpu = load(root, "target/ia64/cpu.h")
    get_match(r"^#define MMU_PHYS_IDX\s+0$", cpu, "physical MMU index")

    generator = function(stripped(load(root, GEN_MEMORY)), "ia64_gen_memory")
    dispatch = cases(switches(generator)[0][2])
    for opcode in OPCODES:
        advanced = "true" if opcode.endswith("SA") else "false"
        expected = f"ia64_gen_speculative_load(ctx,insn,{advanced});break;"
        require(compact(dispatch[opcode]) == expected, f"changed speculative load selection for {opcode}")

    return Path(__file__).with_name("SpecLoadSlot.lean.inc").read_text(encoding="utf-8")
