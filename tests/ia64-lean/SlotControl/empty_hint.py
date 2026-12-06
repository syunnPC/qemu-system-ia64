# SPDX-License-Identifier: GPL-2.0-or-later
"""Check no-effect SYSTEM opcodes through the IA-64 TCG slot frontend."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Integer import check as c
from SlotControl import alu, check
from SlotControl.reify import recognize

HINT_OPCODES = ("HINT_I", "HINT_B", "BRP")
OPCODES = (*HINT_OPCODES, "NOP")
FORWARD_FORMS = ("HINT_F", "HINT_X")


def read_source(root):
    source_opcodes = (*OPCODES, *FORWARD_FORMS)
    source = check.load(root, "target/ia64/translate/translate.c")
    system = check.load(root, "target/ia64/translate/gen-system.c")
    dispatch = c.function(system, "ia64_gen_system")
    _, end, body = c.switches(dispatch)[0]
    empty_cases = c.cases(body)
    c.require(all(c.compact(empty_cases[op]) == "break;" for op in source_opcodes)
              and c.compact(dispatch[end+1:]) == "returnIA64_GEN_CONTINUE;",
              "Changed empty SYSTEM generation")
    table = check.load(root, "target/ia64/decode/opcode.inc")
    c.require(all(re.search(rf"^IA64_OPCODE\({op}, SYSTEM, false, UNKNOWN\)$", table, re.M)
                  for op in source_opcodes), "Changed SYSTEM classification or GR destination")
    classify = c.cases(c.switches(c.function(source, "ia64_insn_is_empty_hint"))[0][2])
    c.require(all(c.compact(classify[op]) == "returntrue;" for op in source_opcodes),
              "Changed empty hint classification")
    translator = c.compact(c.function(source, "ia64_tr_translate_insn"))
    fast = c.compact("""
        if (ia64_insn_is_empty_hint(&insn) &&
            !(record_iipa && track_iipa_for_insn) &&
            !ctx->restart.track_psr_suppression) {
            ia64_gen_check_sequential_native_traps(&insn, skip_x_slot);
            ia64_gen_advance_restart_point(ctx, bundle_ip, slot, skip_x_slot);
            ctx->restart.instruction_group_start =
                ctx->restart.next_instruction_group_start;
            continue;
        }
    """)
    c.require(fast in translator and
              translator.index("ia64_gen_check_instruction_debug(ctx,bundle_ip,slot);") <
              translator.index(fast) <
              translator.index("if(ia64_gen_insn(ctx,&insn,record_iipa&&track_iipa_for_insn))"),
              "Changed empty hint slot fast path or its position")
    for function in (
        "ia64_insn_must_start_group", "ia64_insn_must_end_group", "ia64_insn_requires_slot2",
        "ia64_insn_has_reserved_ar", "ia64_insn_has_illegal_register",
        "ia64_insn_has_reserved_mask_field", "ia64_insn_is_privileged",
        "ia64_insn_psr_ic_must_be_clear", "ia64_insn_needs_16byte_atomics",
        "ia64_insn_may_modify_native_trap_psr", "ia64_insn_may_modify_psr_ic",
        "ia64_insn_may_set_psr_ic", "ia64_insn_may_set_fault_suppression",
    ):
        text = c.compact(c.function(source, function))
        c.require(not any("IA64_OP_"+op in text for op in source_opcodes) and
                  "default:returnfalse;}" in text, f"Changed hint classification at {function}")
    feature = c.compact(c.function(source, "ia64_insn_required_integer_feature"))
    c.require(not any("IA64_OP_"+op in feature for op in source_opcodes)
              and "default:return0;}" in feature, "A no-effect hint now has a feature gate")
    c.require(not set(source_opcodes) & c.fast_sections(source)[2], "Changed hint branchless path")
    predicate_pair = c.compact(c.function(source, "ia64_insn_writes_predicate_pair"))
    c.require(not any("IA64_OP_" + op in predicate_pair for op in source_opcodes)
              and predicate_pair.endswith("default:returnfalse;}"),
              "A no-effect hint now writes a predicate pair")
    recognize(source, "ia64_predicate_nullifies_insn", """
        return insn->opcode != IA64_OP_BR_WEXIT && insn->opcode != IA64_OP_BR_WTOP;
    """)
    recognize(source, "ia64_insn_may_modify_psr_ri", "return insn->opcode == IA64_OP_MOV_GRPSR;")
    recognize(source, "ia64_decode_insn_for_model", """
        Ia64Instruction insn = ia64_decode_insn(unit, raw, address, slot);
        return insn;
    """)
    c.require("caseIA64_GENERATOR_SYSTEM:returnia64_gen_system(ctx,insn,skip,record_iipa,track_psr_suppression);"
              in c.compact(c.function(source, "ia64_gen_dispatch")),
              "Changed SYSTEM dispatch")


def generate(root):
    read_source(root)
    program = alu.generate_published(root, extra_decoders=(*OPCODES, "HINT_X"))
    aliases = "\n".join(f"def publish_{op} := publication .{op}" for op in HINT_OPCODES)
    return "\n\n".join([program, (HERE / "EmptyHint.lean.inc").read_text(),
                        (HERE / "PairedNop.lean.inc").read_text(),
                        (HERE / "ForwardHintEmission.lean.inc").read_text(),
                        (HERE / "BrpEffects.lean.inc").read_text(),
                        "namespace IA64Hint\n" + aliases + "\nend IA64Hint"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--coverage", action="store_true")
    args = parser.parse_args()
    if args.coverage:
        print(json.dumps({f"tcg:{op}": "No-effect SYSTEM opcode through published generic TCG operations"
                          for op in OPCODES}, sort_keys=True))
        return
    program = generate(args.source_root)
    if args.emit_lean:
        args.emit_lean.write_text(program, encoding="utf-8")
        return
    result = check.lean(program, stack_kib=32768)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    print("Slot control: no-effect SYSTEM opcodes refine through generic TCG publication")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
