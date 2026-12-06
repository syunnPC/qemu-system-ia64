# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind assigned FP stores to the typed generic TCG store and helper paths."""

from pathlib import Path

from Decode.check import get_match
from Integer.check import cases, compact, function, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed
from TcgMemory.primitive import check_body


OPCODES = ("STFE", "STF_SPILL", "STFS", "STFD", "STF8")
HELPERS = ("stfe", "stf_spill", "sync_rotating_fr", "getf")
DISPATCH = {
    "STFE": "c8c0109753dc8bc899a25e5deba05ca7658031397c97124c0c5a7fe54990fc9a",
    "STF_SPILL": "52927ea077758b5b8d2b902cfcf64b74aa00b7f9889423c24ce2359cbfa5c5fb",
    "STFS": "fb55e5465fcb60a6a573cc99ebc148ec8be1c7d476d61c51735909ba6e6930b4",
    "STFD": "d569bb781dbda26d0e0886bfec35ca750e49bf760ab1ca3ef0e09914884f77f7",
    "STF8": "ab18c95e2204ce2db70564e3f2098366615236f986c70f566c334e16b6362e5b",
}
TRANSLATOR = {
    "ia64_insn_fp_read_sets": "32fdfb44f4ba8b3e9ddac789eab820ea2c294399bf33aedb94381f3e82e4ef75",
    "ia64_insn_fp_write_sets": "8d22cfe1fd2a2b2d2d0221de8d36a7c408d8fb0c92b1b1692e7b19333fa17506",
    "ia64_fp_reg_set": "abf85bd8b6ced94ff4c96928e02807a4b5048726fafbfe56839ecbfa986d2922",
    "ia64_insn_disabled_fp_isr_flags": "bd3ec796c2d06429d5b6e11628f86db3d1f1482f57689f9fc19692729bb8b946",
    "ia64_gen_check_disabled_fp": "5a6d974dab225fecdae9cd53595ac6ff3a57c3291c7969924f88a705b5a3a28b",
    "ia64_gen_sync_rotating_fr": "fe994be2fb1fe76089c47f96b90d10bc38739067c55531866cb3b4057782a246",
    "ia64_gen_fr_nat_read": "45664307c30855e94ce564276209d3f3c66bb31aafb43d2e51781fd61c902b24",
    "ia64_gen_check_fr_nat_consumption": "0ef1e2a0e6a02c08de0dc7ff4f8bfed2531c03890908ed0738f9aa55b6e276bf",
    "ia64_gen_check_alignment_model": "94e068ff98052d65db1e3f2dc30d4eb9979c17f33b6a7af7bf5ea9f150edb280",
    "ia64_gen_check_alignment_only": "02cc4f9098f349b35a90b34955398780814e0496cba9a97d8948e609913f9a9f",
    "ia64_fr_binary_src": "ee751f52a0c43928c2147200237732cbcda6e53c12eead1c3930205d94923be4",
    "ia64_gen_fr_special_read": "a1e3e1f24d7fa886733f262daadd3e9581e1e27a7f0f42ab9b97d8680d79fbbb",
    "ia64_gen_fr_read_double": "ccef43a9c8468ce53d24e6046d76da3a51d09020f73716a1b06467d73bf9d01b",
}


def generate(root):
    source = load(root, "target/ia64/translate/gen-memory.c")
    dispatch = cases(switches(function(stripped(source), "ia64_gen_memory"))[0][2])
    for op, digest in DISPATCH.items():
        check_body(compact(dispatch[op]), digest, op)
    source = load(root, "target/ia64/translate/translate.c")
    for name, digest in TRANSLATOR.items():
        fixed(source, name, digest)
    cpu = load(root, "target/ia64/cpu.h")
    for literal, expected in (("IA64_PSR_DFL", r"\(1ULL << 18\)"), ("IA64_PSR_DFH", r"\(1ULL << 19\)"),
                              ("IA64_ISR_W", r"\(1ULL << 33\)"), ("IA64_FR_ONE", r"0x3ff0000000000000ULL")):
        get_match(rf"^#define {literal}\s+{expected}$", cpu, literal)
    get_match(r"^    IA64_EXCP_DISABLED_FP = 31,$", cpu, "disabled FP fault")
    get_match(r"typedef enum IA64AlignmentClass \{\s*IA64_ALIGNMENT_GENERIC,\s*"
              r"IA64_ALIGNMENT_INTEGER,\s*IA64_ALIGNMENT_FP,\s*IA64_ALIGNMENT_FP_PAIR,\s*"
              r"IA64_ALIGNMENT_FP_FILL_SPILL,", cpu, "FP alignment classes")
    return Path(__file__).with_name("FpStoreSlot.lean.inc").read_text(encoding="utf-8")
