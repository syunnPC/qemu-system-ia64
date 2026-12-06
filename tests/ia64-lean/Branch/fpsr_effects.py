# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the FPSR status-helper effect projection and fault-request boundary."""

from pathlib import Path

from Integer.check import compact, require
from SlotControl.check import load
from SlotControl.reify import fixed


SOURCE_PINS = {
    "target/ia64/arch/fp.c": {
        "ia64_fp_fchkf": "6e4fd2af69ed052dd0007f20fe8766c08f08dad8de3ca764c51880d6d8ce51d7",
        "ia64_fp_fsetc": "bcaee1de1b984c22d3997b43308d9443b32c1984601e0df089a6f09cb7db8a81",
        "ia64_fp_fclrf": "9060da28a6d11e9c7ce11d5cc26a4ee44f6a0a8f75b1ce9d4a055bdd95b87216",
        "ia64_fpsr_sf_shift": "8ea53bba0c5848fef0cedf4024d963fb975f726d7ade58e0e9368736a5fa8215",
        "ia64_fpsr_sf_controls": "307d5e83964c1b02fdf225ee7d0c73b8debed845d813ac35aee140150dea9830",
    },
    "target/ia64/helper/helper-fp.c": {
        "helper_fchkf": "421f67c83306f7ec7c018d5eec8564987e5736cb06477dcd80d6ef1579c90b80",
        "helper_fsetc": "872adc77c63f5dbc8bf9cce8c87c566c849e2f2560ee6d29112999f518aead08",
        "helper_fclrf": "13de3479fa859d5a7cd564790062fd2ed119e9d8c06196f7da5965dab422b5eb",
    },
    "target/ia64/arch/exception.c": {
        "ia64_raise_exception": "33695fc8b6776e719e55aca247cd296d54bd793549ba9d05c788c0d509718613",
    },
}


def generate(root):
    for path, definitions in SOURCE_PINS.items():
        content = load(root, path)
        for name, pin in definitions.items():
            fixed(content, name, pin)
    fp = compact(load(root, "target/ia64/arch/fp.c"))
    require(all(item in fp for item in (
        "#defineIA64_FPSR_SF_BITS13", "#defineIA64_FPSR_SF0_SHIFT6",
        "#defineIA64_FPSR_SF_CONTROLS_MASK0x7fULL", "#defineIA64_FPSR_SF_FLAGS_MASK0x3fULL",
        "#defineIA64_FPSR_TRAPS_MASK0x3fULL", "#defineIA64_FPSR_SF_FLAGS_SHIFT7", "#defineIA64_FPSR_SF_TD(1U<<6)")),
        "changed FPSR status layout")
    require("staticuint64_tia64_fpsr_sf_flags(constCPUIA64State*env,uint32_tsf){"
            "return(env->ar_fpsr>>(ia64_fpsr_sf_shift(sf)+IA64_FPSR_SF_FLAGS_SHIFT))"
            "&IA64_FPSR_SF_FLAGS_MASK;}" in fp, "changed FPSR flag extraction")
    cpu = compact(load(root, "target/ia64/cpu.h"))
    require("IA64_EXCP_RESERVED_REG_FIELD=27," in cpu, "changed reserved-field exception request")
    exception = compact(load(root, "target/ia64/arch/exception.c"))
    require("G_NORETURNvoidia64_raise_exception(" in exception,
            "changed non-returning FPSR fault edge")
    here = Path(__file__).resolve().parent
    return "\n".join((here / file).read_text(encoding="utf-8") for file in
                     ("FpStatusEffects.lean.inc", "FpCheckFlagEffects.lean.inc"))
