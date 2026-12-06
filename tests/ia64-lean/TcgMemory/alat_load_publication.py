# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the integer advanced and checking load publication to its C dispatch."""

from pathlib import Path

from Memory.source import compact, require
from Ordering.check import cases, function, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed


FAMILIES = {"A": "ADVANCED", "C_CLR": "CHECK", "C_NC": "CHECK"}
OPCODES = tuple(f"LD{size}{suffix}" for suffix in FAMILIES for size in (1, 2, 4, 8))
HELPERS = ("check_load_alat_addr", "alat_load_begin", "advanced_load_allowed",
           "set_alat", "invalidate_alat_reg")
GEN_MEMORY = "target/ia64/translate/gen-memory.c"
BODIES = {
    "ia64_gen_integer_load": "9ba4e2405148f55972fc6d8ba52b8fe8ea1330c497b83fa676f87bc5eae27d5f",
    "ia64_gen_set_check_load_alat": "789a2e54e932941b715709eb39da8ac94875a47e6b9010416bfaac2623e98ac2",
    "ia64_gen_alat_load_begin": "2777441772249f228734757950179245a6d6cc43702789e810498ffe84df12ab",
}


def generate(root):
    source = load(root, GEN_MEMORY)
    for name, digest in BODIES.items():
        fixed(source, name, digest)

    generator = function(stripped(source), "ia64_gen_memory")
    dispatch = cases(switches(generator)[0][2])
    for suffix, kind in FAMILIES.items():
        expected = f"ia64_gen_integer_load(ctx,insn,IA64_INTEGER_LOAD_{kind});break;"
        for width in (1, 2, 4, 8):
            opcode = f"LD{width}{suffix}"
            require(compact(dispatch[opcode]) == expected, f"changed ALAT load selection for {opcode}")

    return Path(__file__).with_name("AlatLoadSlot.lean.inc").read_text(encoding="utf-8")
