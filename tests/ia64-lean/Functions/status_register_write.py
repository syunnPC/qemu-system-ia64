# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind native PSR updates and their restart bookkeeping to the C translator."""

from pathlib import Path
import re

from Integer.check import compact, require
from SlotControl.check import load
from SlotControl.reify import fixed

HERE = Path(__file__).resolve().parent
OPCODES = ("RSM", "SSM", "MOV_GRPSR")
HELPERS = ("rsm", "ssm", "mov_psr_write")


def generate(root):
    translator = load(root, "target/ia64/translate/translate.c")
    for name, digest in (
        ("ia64_insn_may_set_psr_ic", "266de440d898b56d28d9f3153e05d37ac28b46ee7816a697bed3beafdc47cba1"),
        ("ia64_insn_may_modify_psr_ic", "cc19e0571fa0247f693c5123aa07d425cda599abc0aa18cdeafb69317caa5565"),
        ("ia64_update_psr_ic_known", "24d7df35d08f16ebf2e139cd40ee90a4981a5b3c0027213043746611d3dd7eb9"),
        ("ia64_insn_may_modify_native_trap_psr", "1eb9b45aa73f69e9bcb8c68603b5267efcd9956edcce6f86b96661608e4d6f84"),
        ("ia64_insn_may_modify_psr_ri", "82d0fd9eeb8916728540acda46aae41af5e22dab656d9d973af56d66afd4cc1a"),
        ("ia64_gen_native_trap_psr", "028fe1ae20dd8e9d5c19edba8beb1fd64adea49c6ecd30c328f34c2e10b8332b"),
        ("ia64_gen_snapshot_psr_before_insn", "29f2f8d9614636ec6e46409e175ac97ec84941c1f12c2d82395a9859868f5dc3"),
        ("ia64_gen_check_static_native_traps", "d0524fa69b83f02857a5270fa5b2d7a879dd21739c3c7f678a21184ab8ecc062"),
        ("ia64_gen_check_sequential_native_traps", "dd6e2ecbb605ae1323a854e59dd12b2459b61196dfff524a876e502c983dde50"),
        ("ia64_tr_translate_insn", "20bcdf87f0506b2138d5b738068091c1edb0625ebab566ba3c0c32dd5380cc38"),
        ("ia64_gen_insn", "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d"),
    ):
        fixed(translator, name, digest)
    system = load(root, "target/ia64/arch/system.c")
    for name, digest in (
        ("ia64_system_ssm", "5fb3b787d703d6392805b5b51cf240ed66689e25d00d85a3055362c5a4b70916"),
        ("ia64_system_rsm", "82f6d2408c679067c9becdc5bc1613d4cef9fe80fc1af0c5026ffa3984d95146"),
        ("ia64_system_mov_psr_write", "e89cf9d20777a24ac79d9106a4608b10e3f2e4e4a574852d027a73df25a79b72"),
        ("ia64_set_psr", "4b469603675ed6e63b848cb0a32153786c28512d2dcb49d2c6d4720c51a118ab"),
        ("ia64_flush_on_pk_change", "54dbc39595a16f775a7622890781115639b16af3ee8390173ed965ec06a7389c"),
    ):
        fixed(system, name, digest)
    wrappers = load(root, "target/ia64/helper/helper-system.c")
    for name, digest in (
        ("helper_mov_psr_write", "dd14a7b7f07a2d655a6fac6a8d3eb9a6e5cc17fb0d3234650dd09fe4d028fcbf"),
        ("helper_ssm", "52aae512c0ec1c61b75a0c9358e210b93f307238f691199782a8d515c5f5c575"),
        ("helper_rsm", "c6d57df0359c61059dffb68fe3eb2cb6fe69539c229bb36b316025bd8784e87a"),
    ):
        fixed(wrappers, name, digest)
    table = compact(load(root, "target/ia64/decode/opcode.inc"))
    for opcode in OPCODES:
        require(table.count(f"IA64_OPCODE({opcode},SYSTEM,false,UNKNOWN)") == 1,
                f"changed {opcode} dispatch or result classification")
    header = load(root, "target/ia64/cpu.h")
    for field, index in (("IC", 13), ("I", 14), ("PK", 15), ("IS", 34), ("BN", 44), ("VM", 46)):
        require(re.search(rf"(?m)^#define\s+IA64_PSR_{field}\s+\(1ULL << {index}\)", header) is not None,
                f"changed PSR.{field} bit")
    return "\n".join((HERE / name).read_text(encoding="utf-8")
                     for name in ("StatusRegisterWriteEmission.lean.inc", "SystemMaskFamily.lean.inc",
                                  "MovPsrLow.lean.inc"))
