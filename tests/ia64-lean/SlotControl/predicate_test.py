# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the I16, I17 and I30 test emitters and predicate update branches."""

from hashlib import sha256
import re

from Integer import check as c
from SlotControl import check
from SlotControl.reify import recognize


TEST_OPCODES = ("TNAT_Z", "TNAT_NZ", "TF_Z", "TF_NZ", "TBIT_Z", "TBIT_NZ")


def check_test_source(root):
    source = check.load(root, "target/ia64/translate/gen-integer.c")
    arm = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    nat = "d266041046abb854639b0415d12a5b4de529b1a4943029bfbd198723a5b9f610"
    feature = "f01cd1f883dcca555178d1a97e9cf70d914aaa3aafaecfb4b5242cf595fdc881"
    bit = "b79f94ec80424937e91d8871d589c5d4ee3e06308f3180a6eac9533bd3970f61"
    for op, digest in zip(TEST_OPCODES, (nat, nat, feature, feature, bit, bit), strict=True):
        c.require(sha256(c.compact(arm[op]).encode()).hexdigest() == digest,
                  f"Changed {op} operand or condition generation")
    translator = check.load(root, "target/ia64/translate/translate.c")
    update = c.compact(c.function(translator, "ia64_gen_predicate_test_write"))
    c.require(sha256(update.encode()).hexdigest() ==
              "4e3aa7f0af478528cbbe02d65b122ca1c1c9220987f1784ddd8858d69bc5cab8",
              "Changed predicate test update schedule")
    enum = check.load(root, "target/ia64/decode/operand.h")
    c.require("IA64_PRED_UPDATE_NORMAL,IA64_PRED_UPDATE_AND,IA64_PRED_UPDATE_OR,IA64_PRED_UPDATE_OR_ANDCM,"
              in c.compact(enum), "Changed raw predicate update discriminators")
    classify = c.cases(c.switches(c.function(translator, "ia64_insn_writes_predicate_pair"))[0][2])
    c.require(all(c.compact(classify[op]) == "returntrue;" for op in TEST_OPCODES),
              "Changed paired targets for the predicate tests")
    table = check.load(root, "target/ia64/decode/opcode.inc")
    c.require(all(re.search(rf"^IA64_OPCODE\({op}, INTEGER, false, UNKNOWN\)$", table, re.M)
                  for op in TEST_OPCODES), "A test now writes GR")
    cpu_features = c.function(translator, "ia64_insn_required_integer_feature")
    c.require(not set(TEST_OPCODES) & set(re.findall(r"case IA64_OP_(\w+):", cpu_features))
              and c.compact(cpu_features[cpu_features.index("default:"):]) == "default:return0;}",
              "A test now has an integer model gate")
    c.require(not set(TEST_OPCODES) & c.fast_sections(translator)[2],
              "A test now uses the branchless ALU route")
    bitops = check.load(root, "include/qemu/bitops.h")
    recognize(bitops, "extract64", """
        assert(start >= 0 && length > 0 && length <= 64 - start);
        return (value >> start) & (~0ULL >> (64 - length));
    """)
