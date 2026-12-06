# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the CR transfer selected-slot publications to their C emitter."""

from pathlib import Path
import re

from Integer.check import compact, require
from SlotControl.check import load
from SlotControl.reify import fixed

HERE = Path(__file__).resolve().parent


def generate(root):
    translator = load(root, "target/ia64/translate/translate.c")
    for name, digest in (
        ("ia64_gen_check_psr_ic_clear", "2c3462c424b7c2c3635e4df169bd602d507c922c15c1ca61638ab9e49e5e0fa2"),
        ("ia64_insn_psr_ic_must_be_clear", "79b33c238d4dc58bd8111efe4323a95a1aaf7383249625833c1dc9017a01309d"),
        ("ia64_insn_has_illegal_register", "4efa09e06e7b784d8284540fc5dd9e18bfb7d05e31ae289f3d8cd7e220223449"),
        ("ia64_gen_prepare_insn", "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703"),
        ("ia64_insn_is_privileged", "38dc979633c187b6b6410a89988bb76e18ee51bdafecfb983a6c27ee901a39cd"),
    ):
        fixed(translator, name, digest)
    emitter = load(root, "target/ia64/translate/gen-system.c")
    fixed(emitter, "ia64_gen_system",
          "4828ef9c82579aa3d10350fe985049b29319189cdf91ecc7e965779d1a592672")
    fixed(emitter, "ia64_gen_cr_read",
          "512f354f05d2645c7134850cd7dc1571f1f9620e996b67de16590212fb7afd27")
    table = compact(load(root, "target/ia64/decode/opcode.inc"))
    require(table.count("IA64_OPCODE(MOV_CRGR,SYSTEM,true,CLEAR)") == 1,
            "changed MOV_CRGR dispatch or result classification")
    header = load(root, "target/ia64/cpu.h")
    require(re.search(r"\bIA64_CR_SAPIC_LID\s*=\s*64\s*,", header) is not None,
            "changed CR.LID selector")
    require(re.search(r"(?m)^#define\s+IA64_PSR_IC\s+\(1ULL << 13\)", header) is not None,
            "changed PSR.IC width or offset")
    require("uint64_tcr[IA64_CR_COUNT];" in compact(header), "changed CR storage layout")
    fixed(emitter, "ia64_gen_cr_write",
          "f903a2414cec8cfe06e3b0a88d784299491760aec0511d52fe02c7bb10c52f5c")
    require(table.count("IA64_OPCODE(MOV_GRCR,SYSTEM,false,UNKNOWN)") == 1,
            "changed MOV_GRCR dispatch classification")
    require(re.search(r"\bIA64_CR_IIPA\s*=\s*22\s*,", header) is not None,
            "changed CR.IIPA selector")
    return "\n\n".join((HERE / name).read_text(encoding="utf-8") for name in
                       ("ControlRegisterReadEmission.lean.inc", "ControlRegisterWriteEmission.lean.inc"))
