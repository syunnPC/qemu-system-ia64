# SPDX-License-Identifier: GPL-2.0-or-later
"""Source recognition for the plain non-chaining system instruction exit."""

from hashlib import sha256
from pathlib import Path
import re

from Integer.check import cases, compact, require, switches
from SlotControl import alu, check
from SlotControl.reify import fixed, function, numeric_macro

HERE = Path(__file__).resolve().parent

OPCODES = {
    "RFI": "b0ff35742ea5a95fc5ff70c9955134fe73257624eac017a57190939b1941ba68",
    "BSW0": "fe02c21ff4cf7b676ecee0adf32f47688afd2086751c9a7316d32c8a006517b4",
    "BSW1": "b05240aa48a80893f591763e7ed66f60a0d0a7d3ddab0300ed1ae2cd9038b3c7",
    "EPC": "9c652ccdd42766ec34cddb33d0592e4ddfc4bcce6f8bed1ab3f0e2a53dace666",
    "CLRRRB": "4ed7ebee798a84497c73bb9036c672830db4bd6829e00f27591552a2d6ddabfb",
    "CLRRRB_PR": "4ed7ebee798a84497c73bb9036c672830db4bd6829e00f27591552a2d6ddabfb",
}

HELPERS = ("set_psr_bn", "clrrrb_rse", "epc", "rfi")


def generate(root):
    source = check.load(root, "target/ia64/translate/gen-system.c")
    emitter = function(source, "ia64_gen_system")
    dispatch = switches(emitter)[0]
    require(compact(emitter[:dispatch[0]]) ==
            "constIA64SystemOperands*op=&insn->operands.system;"
            "constuint64_tnext_ip=insn->address+16;switch(insn->opcode)",
            "changed system exit destination source")
    routes = cases(dispatch[2])
    opcode_table = check.load(root, "target/ia64/decode/opcode.inc")
    compact_table = compact(opcode_table)
    for opcode, digest in OPCODES.items():
        require(sha256(compact(routes[opcode]).encode()).hexdigest() == digest,
                f"changed {opcode} typed system dispatch")
        require(f"IA64_OPCODE({opcode},SYSTEM,false,UNKNOWN)" in compact_table,
                f"changed {opcode} system metadata")
    translator = check.load(root, "target/ia64/translate/translate.c")
    for name, digest in (
        ("ia64_gen_check_sequential_native_traps", "dd6e2ecbb605ae1323a854e59dd12b2459b61196dfff524a876e502c983dde50"),
        ("ia64_update_psr_ic_known", "24d7df35d08f16ebf2e139cd40ee90a4981a5b3c0027213043746611d3dd7eb9"),
        ("ia64_insn_may_modify_psr_ic", "cc19e0571fa0247f693c5123aa07d425cda599abc0aa18cdeafb69317caa5565"),
        ("ia64_gen_exit_to_completed", "c1045da10f0d93eb0f430c39ced094c4abac4b47d03bf3567fbd037c482f5f7a"),
        ("ia64_gen_exit_to", "ec828681d37fcc346656d4f0de1efc653b3faa9524d14da91726bc6ecc73778d"),
        ("ia64_gen_save_fault_slot_from_ri", "0a05d199b181a8e53cbcfb42b6290f0b76bcf338b7b5df764805ff8406663367"),
        ("ia64_gen_check_static_native_traps", "d0524fa69b83f02857a5270fa5b2d7a879dd21739c3c7f678a21184ab8ecc062"),
        ("ia64_static_native_trap_needed", "4f987f0c47ab49f1bcd825fd49dc1bb25cc8b6a0e8e716077d01936ff688fa1a"),
        ("ia64_gen_check_privileged", "620248de833bf8caa0e491a883d919f318dc483f1ffdb98ccab8780d05735112"),
        ("ia64_gen_check_virtualization", "95bc28101c55b88fc8f7755c58e3808fcb86d6b60d81469b13c21db4d29225d9"),
        ("ia64_gen_clear_ri", "8d755d5559a5d61b197ec6dc41c1ac21819197bc5e7ead1802d55de9591883f0"),
    ):
        fixed(translator, name, digest)
    ordinal = {op: i for i, op in enumerate(re.findall(r"IA64_OPCODE\((\w+),", opcode_table))}
    for name, digest in alu.CLASSIFIERS.items():
        body = fixed(translator, name, digest)
        selected = set(re.findall(r"IA64_OP_(\w+)", body))
        if name == "ia64_insn_must_end_group":
            expected = set(OPCODES) - {"EPC"}
        elif name == "ia64_insn_is_privileged":
            expected = {"BSW0", "BSW1", "RFI"}
        else:
            expected = set()
        require(set(OPCODES).intersection(selected) == expected,
                f"changed system terminal classification in {name}")
        for first, last in re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", body):
            require(not any(ordinal[first] <= ordinal[op] <= ordinal[last] for op in OPCODES),
                    f"system terminal enters additional opcode range in {name}")
    header = check.load(root, "target/ia64/cpu.h")
    for name, number in (("ILLEGAL", 2), ("PRIVILEGED_OP", 25), ("VIRTUALIZATION", 33)):
        require(re.search(rf"\bIA64_EXCP_{name}\s*=\s*{number}\s*,", header) is not None,
                f"changed system terminal exception code {name}")
    require(numeric_macro(header, "IA64_PSR_CPL_MASK", r"\(3ULL << (\d+)\)") == 32,
            "changed system privilege guard mask")
    require(numeric_macro(header, "IA64_PSR_VM", r"\(1ULL << (\d+)\)") == 46,
            "changed system virtualization guard mask")
    size = numeric_macro(header, "IA64_BUNDLE_SIZE", r"(\d+)ULL")
    return (HERE / "SystemTerminalEmission.lean.inc").read_text(encoding="utf-8").replace(
        "@BUNDLE_SIZE@", str(size))
