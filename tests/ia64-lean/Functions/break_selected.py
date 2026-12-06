# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind BREAK's selected-slot helper requests and TCG exits."""

from pathlib import Path
import re

from Integer.check import compact, require
from SlotControl.check import load
from SlotControl.reify import fixed

HERE = Path(__file__).resolve().parent
HELPERS = ("firmware_debug_enter", "firmware_debug_save", "firmware_debug_restore",
           "fpswa_dispatch", "pal_dispatch")


def generate(root):
    translator = load(root, "target/ia64/translate/translate.c")
    for name, digest in (
        ("ia64_is_pal_proc_break", "48fd57d6d271b893e73acd6d3535882f73919d22b1eabedaa17e485d094a204a"),
        ("ia64_is_firmware_debug_break", "cfcf7f62ba7471e20dd98d285342ef4d42e38dbe43bdaad6ff5206f9fca1c77b"),
        ("ia64_gen_exit_to_completed", "c1045da10f0d93eb0f430c39ced094c4abac4b47d03bf3567fbd037c482f5f7a"),
        ("ia64_gen_exit_to", "ec828681d37fcc346656d4f0de1efc653b3faa9524d14da91726bc6ecc73778d"),
        ("ia64_gen_save_fault_slot_from_ri", "0a05d199b181a8e53cbcfb42b6290f0b76bcf338b7b5df764805ff8406663367"),
    ):
        fixed(translator, name, digest)
    fixed(load(root, "target/ia64/decode/decode.c"), "ia64_base_insn",
          "f85665ef1799afedc755513fac45981b99a8e96234d40c3f949e4f8cb76a46c8")
    emitter = load(root, "target/ia64/translate/gen-system.c")
    fixed(emitter, "ia64_gen_system",
          "4828ef9c82579aa3d10350fe985049b29319189cdf91ecc7e965779d1a592672")
    tcg = load(root, "tcg/tcg-op.c")
    for name, digest in (
        ("tcg_gen_andi_i32", "ccb4ceab52b26a8a7260bc998325d896b7ee3346f98190d9b90f89b9aa64b2ff"),
        ("tcg_gen_extract_i32", "d1dbfe1fdc1a39a63bc007cc1672e6b41f061afd61dd8a786d033278f6ec8a59"),
        ("tcg_gen_brcondi_i32", "297f55d0ccb1d80e7221828feaaabf7fed0d4f9522307dec858b21757e0b8dc7"),
        ("tcg_gen_brcond_i32", "a237c8b5baf238ae1a881231ef4ead3377c7835b2b7b6969b36ada1255729fab"),
    ):
        fixed(tcg, name, digest)
    header = load(root, "target/ia64/cpu.h")
    for name, index in (("HALTED", 0), ("EXIT_TB", 1), ("RESUMED", 2)):
        pattern = rf"(?m)^#define IA64_PAL_DISPATCH_{name}\s+\(1U << {index}\)"
        require(re.search(pattern, header) is not None, f"changed PAL flag {name}")
    reason = re.search(r"\bIA64_EXCP_BREAK\s*=\s*(\d+)\s*,", header)
    require(reason is not None, "missing BREAK exception selector")
    table = compact(load(root, "target/ia64/decode/opcode.inc"))
    require(table.count("IA64_OPCODE(BREAK,SYSTEM,false,UNKNOWN)") == 1,
            "changed BREAK dispatch classification")
    return (HERE / "BreakSelectedEmission.lean.inc").read_text(encoding="utf-8").replace("@BR@", reason[1])
