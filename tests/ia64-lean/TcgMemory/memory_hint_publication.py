# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind cache, prefetch, probe and ALAT invalidate TCG dispatch."""

from pathlib import Path

from Decode.check import get_match
from Integer.check import cases, compact, function, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed
from TcgMemory.primitive import check_body


OPCODES = ("INVALA", "LFETCH", "LFETCH_FAULT", "FC", "FC_I", "PROBE_R", "PROBE_W", "PROBE_RW")
HELPERS = ("invala", "lfetch_fault", "fc", "probe", "probe_fault")
DISPATCH = {
    ("INVALA",): "d9728821fc7535f4677e17f3efed912ef917ba47f7cf866964b8d19ec7bdd755",
    ("LFETCH", "LFETCH_FAULT"): "750b4c3a90b4dc46eb9a194d027d701dce8d95b9f5a250257dbb333fddea8706",
    ("FC", "FC_I"): "c9cfb73304abd845c4cc7c0a9e4e0c338ff01da50ba36d1703daa0d27a278a1c",
    ("PROBE_R", "PROBE_W", "PROBE_RW"): "fa6d8418bf55222e8f7471876e3beba3e7351c2b788c88c74ce89f6c497a5c69",
}


def generate(root):
    memory = load(root, "target/ia64/translate/gen-memory.c")
    fixed(memory, "ia64_gen_lfetch",
          "32661f619569e6176e2fa4942a42baa5cc3c3862a0db55116383367e9736c9ea")
    dispatch = cases(switches(function(stripped(memory), "ia64_gen_memory"))[0][2])
    for opcodes, digest in DISPATCH.items():
        for opcode in opcodes:
            check_body(compact(dispatch[opcode]), digest, opcode)
    translator = load(root, "target/ia64/translate/translate.c")
    fixed(translator, "ia64_gen_check_nat_consumption",
          "38757c4729da981b7c099a0fce084307b271fe00ef1ee14c53bb604dbdb49346")
    fixed(translator, "ia64_insn_writes_gr_r1",
          "bd78788433b765d5d182dd911fff0cc99054f8a553dff2f8ee7eb8ef0622003a")
    cpu = load(root, "target/ia64/cpu.h")
    for name, shift in (("IA64_ISR_W", 33), ("IA64_ISR_R", 34), ("IA64_ISR_NA", 35), ("IA64_PSR_ED", 43)):
        get_match(rf"^#define {name}\s+\(1ULL << {shift}\)$", cpu, name)
    return Path(__file__).with_name("MemoryHintSlot.lean.inc").read_text(encoding="utf-8")
