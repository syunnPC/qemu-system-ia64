# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the LD8.FILL/ST8.SPILL issue, NaT reconstruction, and helper request."""

from pathlib import Path

from Decode.check import get_match
from Memory.source import compact
from Ordering.check import cases, function, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed
from TcgMemory.primitive import check_body


OPCODES = ("LD8FILL", "ST8SPILL")
GEN_MEMORY = "target/ia64/translate/gen-memory.c"
DIGESTS = {
    "LD8FILL": "b48457ad91ed5cb5c4a20e111851dfc3a6aad835eaa0a4bfb782f8f5e4c5721f",
    "ST8SPILL": "6d2e4d3ed908f36e54f7200ad0756339410b523a511e8c24cf02f2cfccaba06a",
}


def generate(root):
    source = load(root, GEN_MEMORY)
    fixed(source, "ia64_gen_ld_fill_nat",
          "cd4e9706f44008834ff2505da0b1b771550fbcef30fe41d0b71901522f1cf089")
    dispatch = cases(switches(function(stripped(source), "ia64_gen_memory"))[0][2])
    for opcode, digest in DIGESTS.items():
        check_body(compact(dispatch[opcode]), digest, opcode)
    cpu = load(root, "target/ia64/cpu.h")
    get_match(r"^    IA64_AR_UNAT = 36,$", cpu, "ar.unat register number")
    return Path(__file__).with_name("SpillFillSlot.lean.inc").read_text(encoding="utf-8")
