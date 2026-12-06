# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify generic TCG publication of assigned I14 with admitted bit 13."""

import argparse
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Integer import check as c
from SlotControl import alu, check


def validate(root):
    decoder = check.load(root, "target/ia64/decode/decode.c")
    c.require(c.compact(c.function(decoder, "ia64_deposit_mask")) ==
              "len=ia64_bitfield_effective_len(pos,len);"
              "returnia64_low_mask(len)<<(pos&0x3f);",
              "Changed I14 deposition mask")
    gen = check.load(root, "target/ia64/translate/gen-integer.c")
    opcode = "DEP_IMM"
    arms = {}
    for name in ("ia64_gen_integer", "ia64_gen_native_integer_write", "ia64_gen_native_integer_nat"):
        arms[name] = c.compact(c.cases(c.switches(c.function(gen, name))[0][2])[opcode])
    c.require(arms["ia64_gen_integer"] ==
              "ia64_gen_native_integer_write(insn);ia64_gen_native_integer_nat(insn);break;",
              "Changed I14 integer dispatch")
    c.require(arms["ia64_gen_native_integer_nat"] ==
              "ia64_gen_integer_nat_from_1(insn,op->destination,op->source2);break;",
              "Changed I14 NaT source")
    c.require(arms["ia64_gen_native_integer_write"] == c.compact("""
        { const uint64_t pos = op->immediate & 0x3f;
          const uint64_t len = (op->immediate >> 6) & 0x7f;
          const uint64_t fill = (op->immediate >> 13) & 1;
          uint64_t mask_value = ia64_deposit_mask(pos, len);
          tmp = tcg_temp_new_i64();
          tmp2 = tcg_temp_new_i64();
          tcg_gen_movi_i64(tmp2, ~mask_value);
          tcg_gen_and_i64(tmp, ia64_gr_src(op->source2), tmp2);
          if (fill) {
              tcg_gen_movi_i64(tmp2, mask_value);
              tcg_gen_or_i64(cpu_gr[op->destination], tmp, tmp2);
          } else {
              tcg_gen_mov_i64(cpu_gr[op->destination], tmp);
          }
          break; }
    """), "Changed I14 value sequence")
    translate = check.load(root, "target/ia64/translate/translate.c")
    for name, result in (
        ("ia64_insn_has_invalid_fp_target", "false"),
        ("ia64_insn_has_illegal_register", "false"),
        ("ia64_insn_has_reserved_mask_field", "false"),
        ("ia64_insn_must_start_group", "false"),
        ("ia64_insn_must_end_group", "false"),
        ("ia64_insn_requires_slot2", "false"),
        ("ia64_insn_required_integer_feature", "0"),
        ("ia64_insn_needs_16byte_atomics", "false"),
        ("ia64_insn_is_empty_hint", "false"),
        ("ia64_insn_is_privileged", "false"),
        ("ia64_insn_psr_ic_must_be_clear", "false"),
        ("ia64_insn_may_modify_native_trap_psr", "false"),
    ):
        body = c.compact(c.function(translate, name))
        c.require("IA64_OP_DEP_IMM" not in body and body.endswith(f"default:return{result};}}"),
                  f"Changed I14 admission at {name}")
    c.require(opcode not in c.fast_sections(translate)[2], "I14 switched to fast integer dispatch")
    for bank in ("ia64_insn_fp_read_sets", "ia64_insn_fp_write_sets"):
        body = c.function(translate, bank)
        c.require(opcode not in c.cases(c.switches(body)[0][2]) and c.compact(body).endswith("default:return0;}"),
                  f"Changed I14 FP access at {bank}")
    tcg = check.load(root, "tcg/tcg-op.c")
    for op in ("and", "or"):
        c.require(c.compact(c.function(tcg, f"tcg_gen_{op}_i64")) ==
                  f"tcg_gen_op3_i64(INDEX_op_{op},ret,arg1,arg2);",
                  f"Changed I14 generic {op} publication")
    table = check.load(root, "target/ia64/decode/opcode.inc")
    c.require(re.search(r"^IA64_OPCODE\(DEP_IMM, INTEGER, true, SOURCE_R3\)$", table, re.M),
              "Changed I14 GR or NaT metadata")


def generate(root):
    validate(root)
    return "\n\n".join([alu.generate_published(root, extra_decoders=("DEP_IMM",)),
                       (HERE / "DepImm.lean.inc").read_text(encoding="utf-8")])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    program = generate(args.source_root)
    if args.emit_lean:
        args.emit_lean.write_text(program, encoding="utf-8")
        return
    result = check.lean(program, stack_kib=32768)
    c.require(result.returncode == 0, result.stdout + result.stderr)
    print("DEP_IMM: admitted I14 bit 13=0 through generic TCG publication")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
