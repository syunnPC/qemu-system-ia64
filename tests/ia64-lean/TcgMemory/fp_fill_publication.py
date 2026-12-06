# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the legal LDF.FILL issue to its typed memory-conversion helper."""

from pathlib import Path

from Decode.check import get_match
from Integer.check import cases, compact, function, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed
from TcgMemory.primitive import check_body


OPCODES = ("LDF_FILL",)
HELPERS = ("ldf_fill",)
BODIES = {
    "ia64_gen_fp_load": "b506229b13ecbbca05b3049de48c4beddd8906015a546ba5cf54aef49345630e",
    "ia64_gen_fp_load_value": "1f14aadaa400adbf94b1db0d76494083836773ef9ed93847c76d5d1c0a9fe44b",
    "ia64_fp_load_size": "baa64d0665ce5f301e846a36725349210f7c5345a6fe771b3890ba222d2afdb2",
    "ia64_fp_load_debug_size": "ce4afbf2747803b6d8ba26ba6d0b73c07fc3110e381754de95a84258fcc5728b",
    "ia64_fp_load_natural_alignment": "ce4afbf2747803b6d8ba26ba6d0b73c07fc3110e381754de95a84258fcc5728b",
    "ia64_fp_load_alignment_class": "00c1fefaf55eb2c58eef7d5fa59e2a48175b91b6625c539dcf5ece53627f4ddd",
    "ia64_gen_check_fp_load_alignment": "29674bb76b74fcac92ca484f372d3258323165f541b57f72a8c186c1a8d325cc",
    "ia64_gen_fp_load_base_update": "453d07e25b2ba9457eb02f7c7e8ba31a2e08baaaf0483771b77c0def25cec9f6",
}


def generate(root):
    translator = load(root, "target/ia64/translate/translate.c")
    fixed(translator, "ia64_insn_has_invalid_fp_target",
          "45c0306fd45d9f1874843c03e6a961af33c53e352d6c2f8597629a03bdd51be8")
    fixed(translator, "ia64_tr_translate_insn",
          "20bcdf87f0506b2138d5b738068091c1edb0625ebab566ba3c0c32dd5380cc38")
    source = load(root, "target/ia64/translate/gen-memory.c")
    for name, digest in BODIES.items():
        fixed(source, name, digest)
    dispatch = cases(switches(function(stripped(source), "ia64_gen_memory"))[0][2])
    check_body(compact(dispatch["LDF_FILL"]),
               "a7f3bbfbb574a31fdc3df77727e4b63dc846496fecd35d644d988224ca8fd2b4", "LDF_FILL")
    get_match(r"^#define IA64_ISR_R\s+\(1ULL << 34\)$",
              load(root, "target/ia64/cpu.h"), "FP fill read access")
    return Path(__file__).with_name("FpLoadFill.lean.inc").read_text(encoding="utf-8")
