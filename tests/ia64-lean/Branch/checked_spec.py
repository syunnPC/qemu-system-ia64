# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind I20, M20 and M21 NaT checking to generic TCG publication."""

from hashlib import sha256
from pathlib import Path

from Integer.check import cases, compact, function, require, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed


OPCODES = ("CHK_S",)
HELPERS = ("sync_rotating_fr",)
SOURCE_PINS = {
    "target/ia64/translate/translate.c": {
        "ia64_gen_prepare_insn": "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703",
        "ia64_gen_check_branch": "dea20ced16c41c1e137cec54ae1040fe5f18ae62cd7199171ec28c05110af6b9",
        "ia64_fp_reg_set": "abf85bd8b6ced94ff4c96928e02807a4b5048726fafbfe56839ecbfa986d2922",
        "ia64_insn_fp_read_sets": "32fdfb44f4ba8b3e9ddac789eab820ea2c294399bf33aedb94381f3e82e4ef75",
        "ia64_insn_fp_write_sets": "8d22cfe1fd2a2b2d2d0221de8d36a7c408d8fb0c92b1b1692e7b19333fa17506",
        "ia64_insn_disabled_fp_isr_flags": "bd3ec796c2d06429d5b6e11628f86db3d1f1482f57689f9fc19692729bb8b946",
        "ia64_gen_check_disabled_fp": "5a6d974dab225fecdae9cd53595ac6ff3a57c3291c7969924f88a705b5a3a28b",
        "ia64_gen_sync_rotating_fr": "fe994be2fb1fe76089c47f96b90d10bc38739067c55531866cb3b4057782a246",
        "ia64_gen_gr_nat_read": "a4147dc7899d6eb6b21907930c617c4aa6cfe15418d6a2f0d45eaf918b97023c",
        "ia64_gen_fr_nat_read": "45664307c30855e94ce564276209d3f3c66bb31aafb43d2e51781fd61c902b24",
        "ia64_gen_raise_exception": "be4f82afe4605984a398263e0b2ac956e2e511b313488836e1cbbba33a32b319",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
        "tcg_gen_shri_i64": "183bd64646682ceb96ed1e4fdb30049bedc77154e35a54a39a7235b8728711e4",
        "tcg_gen_brcondi_i64": "ec91dc180db5825de39980783b3b8bd04b0e3212778cef80f8c9351e2136c866",
        "tcg_gen_brcond_i64": "f63f852171720bd13cf1d331896eeb376bc702d899ad4422fabe081d6423ea2b",
        "tcg_gen_brcond_i32": "a237c8b5baf238ae1a881231ef4ead3377c7835b2b7b6969b36ada1255729fab",
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
    },
}


def generate(root):
    for path, definitions in SOURCE_PINS.items():
        source = load(root, path)
        for name, pin in definitions.items():
            fixed(source, name, pin)
    memory = load(root, "target/ia64/translate/gen-memory.c")
    dispatch = cases(switches(function(stripped(memory), "ia64_gen_memory"))[0][2])
    digest = sha256(compact(dispatch["CHK_S"]).encode()).hexdigest()
    require(digest == "d7517f84313b943e980316351901fea1a1c2c5380be09cb35cf1a4287799a01e",
            "changed NaT check semantics for CHK_S")
    return Path(__file__).with_name("CheckedSpeculative.lean.inc").read_text(encoding="utf-8")
