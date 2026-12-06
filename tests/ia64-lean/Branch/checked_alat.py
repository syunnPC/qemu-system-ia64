# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind M22/M23 ALAT checking to the common selected branch envelope."""

from hashlib import sha256
from pathlib import Path

from Integer.check import cases, compact, function, require, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed


OPCODES = ("CHK_A", "CHK_A_CLR")
HELPERS = ("check_load_alat", "check_load_alat_fp")


def generate(root):
    translator = load(root, "target/ia64/translate/translate.c")
    for name, pin in {
        "ia64_gen_check_branch": "dea20ced16c41c1e137cec54ae1040fe5f18ae62cd7199171ec28c05110af6b9",
        "ia64_insn_fp_read_sets": "32fdfb44f4ba8b3e9ddac789eab820ea2c294399bf33aedb94381f3e82e4ef75",
        "ia64_insn_fp_write_sets": "8d22cfe1fd2a2b2d2d0221de8d36a7c408d8fb0c92b1b1692e7b19333fa17506",
    }.items():
        fixed(translator, name, pin)
    tcg = load(root, "tcg/tcg-op.c")
    fixed(tcg, "tcg_gen_xori_i64", "79ddd3330780525fe7f1812fa79ff7505e3e81847de9a6bcd49892787c4f4770")
    fixed(tcg, "tcg_gen_brcondi_i64", "ec91dc180db5825de39980783b3b8bd04b0e3212778cef80f8c9351e2136c866")
    memory = load(root, "target/ia64/translate/gen-memory.c")
    dispatch = cases(switches(function(stripped(memory), "ia64_gen_memory"))[0][2])
    for opcode in OPCODES:
        digest = sha256(compact(dispatch[opcode]).encode()).hexdigest()
        require(digest == "355c9b1a972e1da1f2a8241de6ee92c1153dfb4012d984c23a5a7182d23b9646",
                f"changed ALAT check semantics for {opcode}")
    return Path(__file__).with_name("CheckedAlat.lean.inc").read_text(encoding="utf-8")
