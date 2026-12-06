# SPDX-License-Identifier: GPL-2.0-or-later
"""Check native decode reachability of legacy integer generator tags."""

import argparse
from pathlib import Path
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from FullDecode import check as decode
from FullDecode.cast import Machine
from SlotControl import check

DORMANT = ("MPYSH", "MPYUH", "MUX")


def generate(root):
    with tempfile.TemporaryDirectory(prefix="ia64-dormant-tags-") as tmp:
        machine = Machine(decode.get_ast(root, Path(tmp), True))
        ordinary = decode.decode(machine)
        _, paired, _ = decode.fixup(machine, ordinary)
    args = "(unit : BitVec 3) (raw : BitVec 41) (address : BitVec 64) (slot : BitVec 8)"
    args += " (code : BitVec 5) (l x : BitVec 41)"
    lines = ["import Std.Tactic.BVDecide", "namespace IA64IntegerDisposition",
             "set_option linter.unusedVariables false"]
    for opcode in DORMANT:
        name = f"cSelect{opcode}"
        guard = machine.bits.either(decode.selected(machine, ordinary, opcode),
                                   decode.selected(machine, paired, opcode))
        lines.append(decode.lift_definition(machine.bits, name, args, guard))
        lines.append(f"""
theorem {opcode}_unreachable {args} : {name} unit raw address slot code l x = false := by
  dsimp only [{name}] <;> bv_decide
""")
    lines.append("end IA64IntegerDisposition")
    return "\n\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    source = generate(args.source_root)
    if args.emit_lean:
        args.emit_lean.write_text(source, encoding="utf-8")
        return
    result = check.lean(source)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    print("MPYSH, MPYUH, MUX: all native ordinary and MLX decode inputs exclude these tags")


if __name__ == "__main__":
    main()
