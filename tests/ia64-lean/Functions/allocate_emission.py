# SPDX-License-Identifier: GPL-2.0-or-later
"""Source guards for ALLOC selected-slot publication."""

from pathlib import Path
import re

from SlotControl import alu
from Integer.check import compact, require
from SlotControl.check import load
from SlotControl.reify import fixed

HERE = Path(__file__).resolve().parent


def generate(root):
    translator = load(root, "target/ia64/translate/translate.c")
    for name, digest in (
        ("ia64_gen_prepare_insn", "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703"),
        ("ia64_insn_must_start_group", "e6a9778cf2790e83a486dbc1b9f58121e1bd2fc7b4be80cd4a785b74b5ce1722"),
    ):
        fixed(translator, name, digest)
    fixed(load(root, "target/ia64/translate/gen-system.c"), "ia64_gen_system",
          "4828ef9c82579aa3d10350fe985049b29319189cdf91ecc7e965779d1a592672")
    header = load(root, "target/ia64/cpu.h")
    fixed(header, "ia64_cfm_frame_fields_valid",
          "d3d59dd1a8194e89411af83a86a1f3176e4ce8cf41b7cfc1f9b933f38b22feda")
    for macro in ("#defineIA64_GR_COUNT128", "#defineIA64_STACKED_GR_BASE32",
                  "#defineIA64_STACKED_GR_COUNT(IA64_GR_COUNT-IA64_STACKED_GR_BASE)"):
        require(macro in compact(header), f"changed ALLOC frame constant {macro}")
    opcode_table = load(root, "target/ia64/decode/opcode.inc")
    require(compact(opcode_table).count("IA64_OPCODE(ALLOC,SYSTEM,true,CLEAR)") == 1,
            "changed ALLOC dispatch or result classification")
    ordinal = {opcode: index for index, opcode in
               enumerate(re.findall(r"IA64_OPCODE\((\w+),", opcode_table))}
    for name, digest in alu.CLASSIFIERS.items():
        if name == "ia64_insn_must_start_group":
            continue
        body = fixed(translator, name, digest)
        require("IA64_OP_ALLOC" not in body, f"changed ALLOC classification in {name}")
        for first, last in re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", body):
            require(not (ordinal[first] <= ordinal["ALLOC"] <= ordinal[last]),
                    f"ALLOC is in an opcode range in {name}")
    return (HERE / "AllocateEmission.lean.inc").read_text(encoding="utf-8")
