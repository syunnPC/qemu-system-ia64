# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify assigned M18 SETF through generic TCG publication."""

import argparse
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Floating import frontend, frontend_bitwise, transfer_decode
from Integer import check as c
from SlotControl import check
from SlotControl.reify import fixed


# SDM 2.3 Vol. 3 p. 3:242 and Table 4-37: M18, m=0, x=1,
# major 6, and x6 28 through 31 in SIG, EXP, S, D order.
OPCODES = ("SETF_D", "SETF_S", "SETF_EXP", "SETF_SIG")
DISPATCH = {
    "SETF_D": "ia64_gen_fr_mov(insn->ctx,op->destination,ia64_gr_src(op->source1));",
    "SETF_S": "ia64_gen_fr_mov_s(insn->ctx,op->destination,ia64_gr_src(op->source1));",
    "SETF_EXP": "gen_helper_setf_exp(tcg_env,tcg_constant_i32(op->destination),ia64_gr_src(op->source1));",
    "SETF_SIG": "ia64_gen_fr_mov_sig(insn->ctx,op->destination,ia64_gr_src(op->source1));",
}


def validate(root):
    fp = check.load(root, "target/ia64/translate/gen-fp.c")
    translate = check.load(root, "target/ia64/translate/translate.c")
    tcg = check.load(root, "tcg/tcg-op.c")
    for name, digest in (
        ("ia64_gen_fr_mov_s", "78bb193d99d3da808c1525517eaac6d4cc793a625149e60296e86e4f081a9f83"),
        ("ia64_gen_fr_nat_from_gr", "d59d66d0efbf29db4c3e1800c9f1ef53cc1569109ea410b9b1fbad606cfd9a30"),
        ("ia64_gen_fr_nat_assign", "7f1af3e22791570f729791c0cea3f3d3f0ce7cc754278d101680e92b5492a607"),
    ):
        fixed(translate, name, digest)
    for name, digest in (
        ("tcg_gen_extract_i64", "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132"),
        ("tcg_gen_addi_i64", "2c11242e53180bb106a8016d3ff04091637cb970c497b4c551635655b0d10f37"),
        ("tcg_gen_subi_i64", "de0cfd87d31325ecc7c1d7744823aeccc5bedf649ce06df0a3a5983c5b362a48"),
    ):
        fixed(tcg, name, digest)
    cases = c.cases(c.switches(c.function(fp, "ia64_gen_fp"))[0][2])
    invalid_targets = c.function(translate, "ia64_insn_has_invalid_fp_target")
    invalid = c.cases(c.switches(invalid_targets, "opcode")[0][2])
    intervals = re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)",
                           c.compact(invalid_targets))
    table = check.load(root, "target/ia64/decode/opcode.inc")
    tags = {tag: n for n, tag in enumerate(re.findall(r"^IA64_OPCODE\((\w+),", table, re.M))}
    paired = c.cases(c.switches(c.function(translate, "ia64_insn_writes_predicate_pair"))[0][2])
    for op in OPCODES:
        arm = c.compact(cases[op])
        statement = DISPATCH[op] + "ia64_gen_fr_nat_from_gr(op->destination,op->source1);break;"
        c.require(arm in {statement, "{" + statement + "}"}, f"Changed {op} value/NaT order")
        fixed_target = (any(tags[first] <= tags[op] <= tags[last] for first, last in intervals) or
                        (op in invalid and c.compact(invalid[op]) == "returninsn->operands.common.destination<=1;"))
        c.require(op not in paired and fixed_target,
                  f"Changed {op} target gate")
        c.require(frontend.register_access(translate, "ia64_insn_fp_read_sets", op) == (),
                  f"Changed {op} FP read bank")
        c.require(frontend.register_access(translate, "ia64_insn_fp_write_sets", op) == (".destination",),
                  f"Changed {op} FP write bank")
    frontend.check_admission(root, OPCODES)


def generate(root):
    validate(root)
    return "\n\n".join([
        frontend_bitwise.generate(root, extra_decoders=OPCODES, extra_helpers=("setf_s", "setf_exp")),
        *((HERE / f"TransferWrite{suffix}.lean.inc").read_text(encoding="utf-8")
          for suffix in ("", "Publication")),
        transfer_decode.forward(OPCODES),
        (HERE / "SetfSValue.lean.inc").read_text(encoding="utf-8"),
        (HERE / "TransferWriteSlot.lean.inc").read_text(encoding="utf-8"),
    ])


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
    print("Assigned M18 SETF: all four formats through generic TCG publication")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
