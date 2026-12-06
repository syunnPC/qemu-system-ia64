# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify assigned M19 GETF through generic TCG and typed helper publication."""

import argparse
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Floating import frontend, frontend_bitwise, transfer_decode
from Integer import check as c
from SlotControl import check
from SlotControl.reify import fixed


# SDM 2.3 Vol. 3 p. 3:143 and Table 4-33: M19, m=0, x=1,
# major 4, and x6 28 through 31 in SIG, EXP, S, D order.
OPCODES = ("GETF_D", "GETF_S", "GETF_SIG", "GETF_EXP")


def validate(root):
    fp = check.load(root, "target/ia64/translate/gen-fp.c")
    translate = check.load(root, "target/ia64/translate/translate.c")
    fixed(fp, "ia64_fixed_fr_getf_value",
          "5fecb42db5533440f677203afed3602368a6b55310ed378cc4f59f5847177f8c")
    fixed(fp, "ia64_gen_getf",
          "26b0f24c9f0ec86a6a68cd9c4086907aa8eb61e98aa312e0bdaa76f4cd62c3b3")
    fixed(translate, "ia64_gen_fr_nat_read",
          "45664307c30855e94ce564276209d3f3c66bb31aafb43d2e51781fd61c902b24")
    fixed(translate, "ia64_gen_fr_read_double",
          "ccef43a9c8468ce53d24e6046d76da3a51d09020f73716a1b06467d73bf9d01b")
    fixed(translate, "ia64_insn_writes_gr_r1",
          "bd78788433b765d5d182dd911fff0cc99054f8a553dff2f8ee7eb8ef0622003a")
    c.require(c.compact(c.function(translate, "ia64_gen_gr_write_nat_clear")) ==
              "if(reg==0){return;}tcg_gen_mov_i64(cpu_gr[reg],value);ia64_gen_gr_nat_clear(insn,reg);",
              "Changed GETF fixed GR write")
    cases = c.cases(c.switches(c.function(fp, "ia64_gen_fp"))[0][2])
    paired = c.cases(c.switches(c.function(translate, "ia64_insn_writes_predicate_pair"))[0][2])
    for mode, op in enumerate(OPCODES):
        c.require(c.compact(cases[op]) == f"ia64_gen_getf(insn,{mode});break;",
                  f"Changed {op} mode")
        c.require(op not in paired, f"{op} now writes a predicate pair")
        c.require(frontend.register_access(translate, "ia64_insn_fp_read_sets", op) == (".first",),
                  f"Changed {op} FP read bank")
        c.require(frontend.register_access(translate, "ia64_insn_fp_write_sets", op) == (),
                  f"Changed {op} FP write bank")
    frontend.check_admission(root, OPCODES, gr_writers=OPCODES)


def generate(root):
    validate(root)
    return "\n\n".join([
        frontend_bitwise.generate(root, extra_decoders=OPCODES, extra_helpers=("getf",)),
        (HERE / "TransferRead.lean.inc").read_text(encoding="utf-8"),
        transfer_decode.forward(OPCODES),
        (HERE / "TransferReadSlot.lean.inc").read_text(encoding="utf-8"),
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
    print("Assigned M19 GETF: all four formats through generic TCG publication")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
