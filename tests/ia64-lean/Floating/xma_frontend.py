# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify F2 XMA/XMPY through generic TCG publication."""

import argparse
import json
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Floating import check as semantics, frontend, frontend_bitwise
from HelperEmitters import check as h
from Integer import check as c
from SlotControl import check
from SlotControl.reify import fixed

OPCODES = ("XMA_L", "XMA_H", "XMA_HU", "XMPY_HU")


def validate(root):
    fp = check.load(root, "target/ia64/translate/gen-fp.c")
    translation = check.load(root, "target/ia64/translate/translate.c")
    host_utils = check.load(root, "include/qemu/host-utils.h")
    tcg = check.load(root, "tcg/tcg-op.c")
    fixed(fp, "ia64_gen_xma",
          "a15089bc53b5a1b6d87a40c7003a2fe2cd79fbdf3eba97efbf20f242fc7361e9")
    fixed(translation, "ia64_gen_fr_sig_mask_read",
          "439893cdded90bfd52963385f8af0b00ec36cefa3c68280300a7b14015f22e92")
    c.require(c.compact(c.function(host_utils, "ctz64")) ==
              "returnval?__builtin_ctzll(val):64;", "Changed ctz64 contract")
    for name, digest in (
        ("tcg_gen_mulu2_i64", "a64eb90e4d03cd2b556927aa42fd9c686ee7bdb50b836eb1403f54383706b48d"),
        ("tcg_gen_muls2_i64", "6926dfc8fe210165f315a33ddf223806e56e31ddd728e4da5e7824ec78f9b4fe"),
        ("tcg_gen_add2_i64", "70df05790e23981cc4109fb9ad2d66552b334961a91e37903fb5f158ab9012cd"),
    ):
        fixed(tcg, name, digest)
    for arity in (3, 4):
        params = ",".join(f"tcgv_i64_arg(a{n})" for n in range(1, arity + 1))
        body = c.compact(c.function(tcg, f"tcg_gen_op{arity}_i64"))
        c.require(body == f"tcg_gen_op{arity}(opc,TCG_TYPE_I64,{params});",
                  f"Changed generic i64 width or {arity}-operand order")
    for op in ("add", "and", "mul", "sub"):
        actual = c.compact(c.function(tcg, f"tcg_gen_{op}_i64"))
        c.require(actual == f"tcg_gen_op3_i64(INDEX_op_{op},ret,arg1,arg2);",
                  f"Changed generic XMA {op} publication")
    cases = c.cases(c.switches(c.function(fp, "ia64_gen_fp"))[0][2])
    paired = c.cases(c.switches(c.function(translation, "ia64_insn_writes_predicate_pair"))[0][2])
    for mode, op in enumerate(OPCODES):
        c.require(c.compact(cases[op]) == f"ia64_gen_xma(insn,{mode});break;",
                  f"Changed {op} mode")
        c.require(frontend.register_access(translation, "ia64_insn_fp_read_sets", op)
                  == (".first", ".second", ".third"), f"Changed {op} read banks")
        c.require(frontend.register_access(translation, "ia64_insn_fp_write_sets", op)
                  == (".destination",), f"Changed {op} write bank")
        c.require(op not in paired, f"{op} now writes a predicate pair")
    frontend.check_admission(root, OPCODES)



def generate_runtime_mul_helpers(root):
    records = {}
    rows = []
    runtime = h.read("accel/tcg/tcg-runtime.h", root)
    for row in h.HELPER_ROWS.finditer(runtime):
        name, *fields = [item.strip() for item in row["args"].split(",")]
        if name not in {"mulsh_i64", "muluh_i64"}:
            continue
        h.require(row["flagged"] and int(row["arity"]) == 2 and len(fields) == 4,
                  f"Changed generic multiply helper declaration for {name}")
        flag, result, *args = fields
        records[name] = (result, args, h.FLAGS[flag])
        rows.append(row[0])
    h.require(records.keys() == {"mulsh_i64", "muluh_i64"},
              "Missing generic high-word multiply helpers")
    compiled = h.ast_projection(records, "\n".join(rows), root)
    layouts = h.call_layouts(root)
    lines = ["namespace IA64XmaPublication",
             "open IA64HelperEmitters (Host Wrapper)"]
    for name in records:
        lines.append(f"def compiled_{name} : Host → Wrapper")
        for host in h.HOSTS:
            wrapper = compiled[host, "wrappers"][name]
            meta = compiled[host, "metadata"][name]
            term = h.wrapper_term(wrapper, meta, layouts[wrapper.call_arity])
            lines.append(f"  | .{host} => {term}")
    lines.append("end IA64XmaPublication")
    return "\n".join(lines)


def generate(root):
    validate(root)
    aliases = "\n".join(
        f"def publish_{op} s o f host abi exit site := bundlePublication s o f host abi exit site .{op}"
        for op in OPCODES
    )
    return "\n\n".join([
        frontend_bitwise.generate(root, extra_decoders=OPCODES, extra_helpers=("xma",)),
        generate_runtime_mul_helpers(root),
        *((HERE / f"Xma{name}.lean.inc").read_text()
          for name in ("PackedScan", "Wide", "Body", "Helper", "Publish", "Slot")),
        "namespace IA64XmaPublication\n" + aliases + "\nend IA64XmaPublication",
        semantics.generate(root, selected_operations="xma", include_decoder=False)
        .replace("import Std.Tactic.BVDecide\n", "", 1),
        (HERE / "NativeXma.lean.inc").read_text(encoding="utf-8"),
    ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--coverage", action="store_true")
    args = parser.parse_args()
    if args.coverage:
        print(json.dumps({f"tcg:{op}": "F2 direct and fallback generic TCG publication"
                          for op in OPCODES}, sort_keys=True))
        return
    program = generate(args.source_root)
    if args.emit_lean:
        args.emit_lean.write_text(program, encoding="utf-8")
        return
    result = check.lean(program, stack_kib=32768)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    print("Floating F2 frontend: four opcodes refine through generic TCG publication")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
