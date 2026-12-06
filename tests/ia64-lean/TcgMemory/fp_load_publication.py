# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind regular, speculative, advanced, and checking single FP load publication."""

from pathlib import Path

from Decode.check import get_match
from Integer.check import cases, compact, function, require, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed


OPCODES = ("LDFE", "LDFS", "LDFD", "LDF8")
HELPERS = ("ldfe", "check_load_alat_fp_addr", "set_alat_fp", "invalidate_alat_fp_reg",
           "speculative_probe", "speculative_probe_pa", "setf_s")
BODIES = {
    "target/ia64/translate/gen-memory.c": {
        "ia64_fp_load_alat_size": "9b09ff8199eb7c3ab36fe8cc7b75d93fb7943f85874cc423685d93d2a053e8c1",
        "ia64_gen_fp_load_advanced_fail_value": "4108df8ac95c0beed3dfe245b6e636a555aff729615811a969326219582ddc6c",
        "ia64_gen_speculative_load_probe": "1c98867c98be8a99daca9eb25362598e9fd024a2d65745ebd29fd6a549d66ba1",
        "ia64_gen_set_check_load_alat": "789a2e54e932941b715709eb39da8ac94875a47e6b9010416bfaac2623e98ac2",
    },
    "target/ia64/translate/translate.c": {
        "ia64_gen_fr_load": "9a88eb0ef7cde3646ad45dcb0a7a7a18bb99f17cd647a87bfc5e859d6a1d1c89",
        "ia64_gen_fr_mov_s": "78bb193d99d3da808c1525517eaac6d4cc793a625149e60296e86e4f081a9f83",
        "ia64_gen_fr_ld_s": "a2d33d178bb1eb1c4aa357c0197d841ea696999288cbee68942dde42b736db8d",
        "ia64_gen_fr_ld": "d110ba6f772cdcfe75a5785e1b8c14ecfbd8da441ce3375fcd0a901cebcf4dea",
        "ia64_gen_fr_ld_sig": "e12af3cdb2df0964b550085f3b5c7ca6a394ab493d78b8fd1584541efd485984",
        "ia64_gen_fr_mov": "8f2ec44e1d3868d508c2485e4153b2da942e864159081be53f1a3f0ad742fa8e",
        "ia64_gen_fr_mov_sig": "165ecdcbc9f0533895161703437786e86648525df9a9139f2b9f5a59a44abf40",
        "ia64_fr_is_writable": "e2e7c0bcedce5a20d2a0ee90e5ee52735492c8b470e6c860d9fcd0eabbfa5268",
        "ia64_gen_fr_set_nat": "8cb5beca841e5c2ec8551c74260c69337fc5b0375d24f5816f8825ba8df28146",
        "ia64_gen_fr_nat_set": "cb7112341b06545b40fd388b5883c4efeaf72296f276d4745e45802061263336",
        "ia64_gen_fr_nat_clear": "a76b7f87c9d8871cf31f67977a561343122ed990e5afec2b7758b4448e0ea4fd",
        "ia64_gen_fr_sig_set": "e242f6092eedb6c7697b4dc49557946d419e0d56805d7276b175d3108d06ebef",
        "ia64_gen_fr_sig_clear": "8dd00cfbd311a74cb9554348cfb592273b694bb47401acca0bfe39f5959ec238",
        "ia64_gen_fr_ext_clear": "a1e5313d026043382d92675d7adcd5aaee5cbb297f07ddcd492b05d25df6a140",
        "ia64_gen_fr_mark_written": "82f87ce93ceb75016bbb901c54d0ff6d9785b6f2edcd13cee1fc06352d1aa94c",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
        "tcg_gen_ori_i64": "6b8ffe10b5993200f000f1e7369102b18fe206f2513d19f37724a8a68cb7d1fb",
        "tcg_gen_mov_i64": "4e1f97f6a105fbe2fb73f2ebac8d6489dcac5c67906a4addd7cba9ed67a55810",
        "tcg_gen_movi_i64": "aca2e1ad21938bb6129a436ff5482ce468389ec2889c0a3f8820fb80df4c8dbc",
        "tcg_gen_st_i64": "faaff49b6378d2fc7f369c32414cf704e5c1fae8cc343a2de3e37cff37fd8c0b",
        "tcg_gen_st8_i32": "bdc958ff423677680736ca5aa87a83ae262e07bf22cf99388163bb4bed207b30",
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_subi_i64": "de0cfd87d31325ecc7c1d7744823aeccc5bedf649ce06df0a3a5983c5b362a48",
    },
}


def generate(root):
    for path, functions in BODIES.items():
        source = load(root, path)
        for name, digest in functions.items():
            fixed(source, name, digest)
    source = load(root, "target/ia64/translate/gen-memory.c")
    dispatch = cases(switches(function(stripped(source), "ia64_gen_memory"))[0][2])
    for opcode in OPCODES:
        require(compact(dispatch[opcode]) == "ia64_gen_fp_load(ctx,insn);break;",
                f"changed FP load dispatch for {opcode}")
    cpu = load(root, "target/ia64/cpu.h")
    for name, index in (("IA64_ISR_SP", 36), ("IA64_PSR_MFL", 4), ("IA64_PSR_MFH", 5)):
        get_match(rf"^#define {name}\s+\(1ULL << {index}\)$", cpu, name)
    return Path(__file__).with_name("FpLoadSlot.lean.inc").read_text(encoding="utf-8")
