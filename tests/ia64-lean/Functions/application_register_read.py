# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind AR transfer selected-slot publications to the system emitter."""

from pathlib import Path

from Integer.check import compact, require
from SlotControl.check import load
from SlotControl.reify import fixed

HERE = Path(__file__).resolve().parent
HELPERS = ("read_ar", "itc_read", "write_ar")


def generate(root):
    translator = load(root, "target/ia64/translate/translate.c")
    for name, digest in (
        ("ia64_ar_is_simple", "43022c7e5c7c05025d60a429ee381a1835ecbf113d7581b86fe95d848da0e2ff"),
        ("ia64_gen_read_simple_ar", "2bf37dc38f5c1d49a47559bd46b7fdb683eef37b605aebcea3b734c1110a38a4"),
        ("ia64_gen_write_simple_ar", "f730c9a23afd76bb06437d2333e149f286d238eb3d01b76add253fa16ad19d0c"),
        ("ia64_clock_access_needs_io", "95abff749ee8fa7c08027da6276a37a3318e902af7bc185f02c8f4bc08b84b6e"),
    ):
        fixed(translator, name, digest)
    fixed(load(root, "accel/tcg/translator.c"), "translator_io_start",
          "c3cf0d75a6fcf97dcafd16496baa8d3a1b10f93ffabd639e9734bc801d853016")
    table = compact(load(root, "target/ia64/decode/opcode.inc"))
    require(table.count("IA64_OPCODE(MOV_ARGR,SYSTEM,true,CLEAR)") == 1,
            "changed MOV_ARGR dispatch or result classification")
    for opcode in ("MOV_GRAR", "MOV_IMMAR"):
        require(table.count(f"IA64_OPCODE({opcode},SYSTEM,false,UNKNOWN)") == 1,
                f"changed {opcode} dispatch classification")
    header = load(root, "target/ia64/cpu.h")
    require("uint64_tar[IA64_AR_COUNT];" in compact(header), "changed AR storage layout")
    return "\n\n".join((HERE / name).read_text(encoding="utf-8") for name in
                       ("ApplicationRegisterReadEmission.lean.inc", "ApplicationRegisterWriteEmission.lean.inc"))
