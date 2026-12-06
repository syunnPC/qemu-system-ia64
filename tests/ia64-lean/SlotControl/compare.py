# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind native integer comparison schedules to the translator's C switch."""

import argparse
from hashlib import sha256
import json
import re
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from FullDecode.forms import COMPARE
from Integer import check as c
from SlotControl import check
from SlotControl.predicate_test import TEST_OPCODES, check_test_source


def compare_recipes(root):
    source = check.load(root, "target/ia64/translate/gen-integer.c")
    _, body, section, cases = c.comparison_dispatch(source)
    for fragment, digest in (
        (body[:section[0]], "bcc378f5ee752d6b6ab7e920ccf08e860cf8e7ef6405ac4e0af0f8e901ae8d23"),
        (body[section[1]+1:], "94ace0fa4194fbf7bfbbf098cce478139210d5fa7ae06f067179a97a88710a1b"),
    ):
        c.require(sha256(c.compact(fragment).encode()).hexdigest() == digest,
                  "The shared comparison emission schedule changed")
    actual = []
    expected = []
    for opcode in COMPARE:
        cond, flags = c.compare_signature(cases[opcode])
        wide, relation, mode, immediate = c.COMPARE_OPCODE.fullmatch(opcode).groups()
        updates = {"is_and": ".andBoth", "is_or": ".orBoth", "is_or_andcm": ".orAndComplement"}
        active = set(updates) & flags
        c.require(len(active) <= 1, f"Conflicting parallel compare flags for {opcode}")
        c.require("is_signed_cmp4" not in flags or "is_cmp4" in flags, f"Unqualified signed CMP4 flag for {opcode}")
        update = updates[next(iter(active))] if active else ".complement"
        extend = (".signed32" if "is_signed_cmp4" in flags else ".unsigned32"
                  if "is_cmp4" in flags else ".full64")
        actual.append(f"  | .{opcode} => ⟨.{cond.lower()}, {extend}, "
                      f"{str('is_cmp_imm' in flags).lower()}, {update}⟩")
        wanted = {None: ".complement", "_AND": ".andBoth", "_OR": ".orBoth",
                  "_OR_ANDCM": ".orAndComplement"}[mode]
        size = ".full64" if not wide else (".signed32" if relation in {"GT", "LT", "GE", "LE"} else ".unsigned32")
        expected.append(f"  | .{opcode} => ⟨.{relation.lower()}, {size}, "
                        f"{str(bool(immediate)).lower()}, {wanted}⟩")
    return "\n".join([
        "namespace IA64Compare", "inductive Opcode where", *(f"  | {op}" for op in COMPARE),
        "", "def cRecipe : Opcode → Recipe", *actual, "",
        "def expectedRecipe : Opcode → Recipe", *expected, "",
        "theorem recipes_match (op : Opcode) : cRecipe op = expectedRecipe op := by",
        "  cases op <;> rfl", "", "end IA64Compare", "",
    ])


def compare_caller(root):
    from SlotControl.reify import recognize

    source = check.load(root, "target/ia64/translate/translate.c")
    recognize(source, "ia64_compare_has_equal_targets", """
        return insn->operands.common.auxiliary1 ==
               insn->operands.common.auxiliary2 &&
               ia64_insn_writes_predicate_pair(insn);
    """)
    recognize(source, "ia64_gen_clear_unc_compare_targets", """
        uint32_t targets[] = { insn->operands.common.auxiliary1, insn->operands.common.auxiliary2 };
        if (!insn->compare_unc || qp_known == IA64_PREDICATE_ONE) { return; }
        for (int i = 0; i < ARRAY_SIZE(targets); i++) {
            uint32_t p = targets[i];
            if (p != 0) {
                if (qp_known == IA64_PREDICATE_ZERO) { tcg_gen_movi_i64(cpu_pr[p], 0); }
                else {
                    tcg_gen_movcond_i64(TCG_COND_EQ, cpu_pr[p], qp_value,
                                        tcg_constant_i64(0), tcg_constant_i64(0), cpu_pr[p]);
                }
                ia64_predicate_set_known(ctx, p, qp_known == IA64_PREDICATE_ZERO
                                                 ? IA64_PREDICATE_ZERO : IA64_PREDICATE_UNKNOWN);
            }
        }
    """)
    classify = c.cases(c.switches(c.function(source, "ia64_insn_writes_predicate_pair"))[0][2])
    c.require(all(c.compact(classify[op]) == "returntrue;" for op in COMPARE),
              "Comparison predicate target classification changed")
    table = check.load(root, "target/ia64/decode/opcode.inc")
    c.require(all(re.search(rf"^IA64_OPCODE\({op}, INTEGER, false, UNKNOWN\)$", table, re.M)
                  for op in COMPARE), "A comparison now writes a general register")
    feature = c.function(source, "ia64_insn_required_integer_feature")
    c.require(not COMPARE.keys() & set(re.findall(r"case IA64_OP_(\w+):", feature))
              and c.compact(feature[feature.index("default:"):]) == "default:return0;}",
              "A comparison now requires an integer model feature")
    c.require(not COMPARE.keys() & c.fast_sections(source)[2],
              "A comparison now uses the branchless integer path")
    translator = c.compact(c.function(source, "ia64_gen_prepare_insn"))
    c.require(c.compact("""
        if ((insn->compare_unc || (insn->clear_p2_before_predicate &&
                                   insn->qp == insn->operands.common.auxiliary2)) &&
            insn->qp != 0) {
            TCGv_i64 saved_qp = tcg_temp_new_i64();
            tcg_gen_mov_i64(saved_qp, qp_value);
            qp_value = saved_qp;
        }
    """) in translator, "Changed qualifier snapshot")
    c.require("if(insn->compare_unc&&ia64_compare_has_equal_targets(insn)){"
              "ia64_gen_raise_exception(IA64_EXCP_ILLEGAL,insn->address,insn->raw,insn->slot);"
              "returnIA64_PREPARE_NORETURN;}" in translator
              and translator.index("if(insn->compare_unc&&ia64_compare_has_equal_targets(insn))")
              < translator.index("ia64_gen_clear_unc_compare_targets(ctx,insn,qp_value,qp_known);"),
              "Changed pre-predicate .unc fault or clear order")
    c.require("if(ia64_compare_has_equal_targets(insn)){"
              "ia64_gen_raise_exception(IA64_EXCP_ILLEGAL,insn->address,insn->raw,insn->slot);"
              "if(skip==NULL){returnIA64_PREPARE_NORETURN;}ia64_gen_predicate_end(skip);"
              "returnIA64_PREPARE_COMPLETE;}" in translator,
              "Changed qualified equal-target fault")
    wrappers = check.load(root, "tcg/tcg-op.c")
    recognize(wrappers, "tcg_gen_br", "add_as_label_use(l, tcg_gen_op1(INDEX_op_br, 0, label_arg(l)));")
    recognize(wrappers, "tcg_gen_setcond_i64", """
        if (cond == TCG_COND_ALWAYS) { tcg_gen_movi_i64(ret, 1); }
        else if (cond == TCG_COND_NEVER) { tcg_gen_movi_i64(ret, 0); }
        else { tcg_gen_op4i_i64(INDEX_op_setcond, ret, arg1, arg2, cond); }
    """)
    recognize(wrappers, "tcg_gen_op4i_i64",
              "tcg_gen_op4(opc, TCG_TYPE_I64, tcgv_i64_arg(a1), tcgv_i64_arg(a2), tcgv_i64_arg(a3), a4);")


def compare_decode(selected):
    result = [
        "namespace IA64Compare", "open FullDecodeImplementation FullDecodeSpec",
        "def format : Opcode → Form",
        *(f"  | .{op} => {COMPARE[op]}" for op in COMPARE),
        "def decoder : Opcode → Word → Word → Word → BitVec 2 → Observation",
        *(f"  | .{op} => bundle{op}" if op in selected else f"  | .{op} => fun _ _ _ _ => 0" for op in COMPARE),
        "def selected : Opcode → Prop",
        *(f"  | .{op} => {'True' if op in selected else 'False'}" for op in COMPARE),
        "theorem fullDecode (op : Opcode) (active : selected op) :",
        "    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) (decoder op) := by",
        "  cases op",
        *(f"  · exact {op}_complete" if op in selected else "  · exact False.elim active" for op in COMPARE),
        "end IA64Compare",
    ]
    return "\n".join(result)


VERIFIED = tuple(COMPARE)


def generate(root, opcodes):
    from SlotControl import alu

    compare_caller(root)
    check_test_source(root)
    proof = "\n".join([
        *(f"def publish_{op} := comparePublication .{op} True.intro" for op in opcodes),
        *(f"def publish_{op} := testPublication .{op}" for op in TEST_OPCODES),
    ])
    return "\n\n".join([
        alu.generate_published(root, extra_decoders=(*opcodes, *TEST_OPCODES)),
        (HERE / "CompareSpec.lean.inc").read_text(),
        compare_recipes(root),
        (HERE / "CompareBody.lean.inc").read_text(),
        (HERE / "CompareSlot.lean.inc").read_text(),
        compare_decode(opcodes),
        (HERE / "ComparePublish.lean.inc").read_text(),
        (HERE / "PredicateTest.lean.inc").read_text(),
        (HERE / "PredicateEffects.lean.inc").read_text(),
        "namespace IA64Compare\n" + proof + "\nend IA64Compare",
    ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--coverage", action="store_true")
    args = parser.parse_args()
    if args.coverage:
        print(json.dumps({f"tcg:{op}": "Integer predicate slot through published generic TCG operations"
                          for op in (*VERIFIED, *TEST_OPCODES)}, sort_keys=True))
        return
    program = generate(args.source_root, VERIFIED)
    if args.emit_lean:
        args.emit_lean.write_text(program, encoding="utf-8")
        return
    result = check.lean(program, stack_kib=32768)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    print(f"Slot control: {len(VERIFIED) + len(TEST_OPCODES)} integer predicate opcodes refine through generic TCG publication")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
