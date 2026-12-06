#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify the complete IA-64 helper emitter wrappers at the tcg_gen_callN boundary."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))

from HelperEmitters.clang_ast import collect, require
from Integer.check import compact, function, stripped


HELPER_ROWS = re.compile(r"(?m)^DEF_HELPER(?P<flagged>_FLAGS)?_(?P<arity>\d+)\((?P<args>[^()]*)\)")
HOSTS = {"amd64": "x86_64-linux-gnu", "aarch64": "aarch64-linux-gnu"}
FLAGS = {"0": 0, "TCG_CALL_NO_WG": 2, "TCG_CALL_NO_RWG": 1,
         "TCG_CALL_NO_RWG_SE": 5, "TCG_CALL_NO_WG_SE": 6}
CTYPES = {
    "void": "void", "noreturn": "void", "i32": "uint32_t", "i64": "uint64_t",
    "i128": "Int128", "env": "CPUArchState *", "ptr": "void *", "cptr": "const void *",
    "tl": "target_ulong",
}
LEAN_TYPES = {"void": "noResult", "noreturn": "noReturn", "tl": "targetLong"}


def read(path, root=ROOT):
    return stripped((root / path).read_text())


def declarations(root=ROOT):
    source = read("target/ia64/helper.h", root)
    records = {}
    rows = []
    for row in HELPER_ROWS.finditer(source):
        name, *fields = [item.strip() for item in row["args"].split(",")]
        flags = FLAGS[fields.pop(0)] if row["flagged"] else 0
        output, *inputs = fields
        require(name not in records and len(inputs) == int(row["arity"]),
                f"Malformed IA-64 helper declaration {name}")
        require(output in CTYPES and all(type_ in CTYPES for type_ in inputs),
                f"Unknown declared helper type in {name}")
        records[name] = output, inputs, flags
        rows.append(row[0])
    require(records and len(rows) == len(re.findall(r"(?m)^DEF_HELPER", source)),
            "Incomplete IA-64 helper declaration extraction")
    return records, "\n".join(rows)


def lines(pattern, source, count=None):
    found = re.findall(pattern, source, re.M)
    require(found and (count is None or len(found) == count), f"Missing C declarations {pattern}")
    return "\n".join(found)


def fixture(translation_bits, root=ROOT):
    source = read("include/tcg/tcg.h", root)
    glue = lines(r"^#define (?:xglue|glue)\([^\n]+", read("include/qemu/compiler.h", root), 2)
    return "\n".join([
        "#include <stddef.h>",
        "#include <stdint.h>",
        "#define TCG_H",
        "#define SOFTFLOAT_TYPES_H",
        "#define COMPILING_PER_TARGET 1",
        "#define G_NORETURN __attribute__((noreturn))",
        f"#define TARGET_LONG_BITS {translation_bits}",
        glue,
        "typedef struct CPUArchState CPUArchState;",
        "typedef __int128 Int128;",
        "typedef struct TCGTemp TCGTemp;",
        "typedef struct TCGHelperInfo TCGHelperInfo;",
        lines(r"^typedef struct TCGv_(?:i32|i64|i128|ptr)_d \*TCGv_\w+;", source, 4),
        lines(r"^#define TCG_CALL_NO_\w+[^\n]+", source),
        lines(r"^static inline TCGTemp \*tcgv_(?:i32|i64|i128|ptr)_temp\([^\n]+", source, 4)
              .replace("static inline ", "").replace("\n", ";\n") + ";",
        lines(r"^void tcg_gen_call[0-7]\([^;]+;", source, 8),
        '#define HELPER_H "selected-helpers.h"',
        '#include "exec/helper-proto.h.inc"',
        '#include "exec/helper-gen.h.inc"',
        '#include "exec/helper-info.c.inc"',
        "",
    ])


def ast_projection(records, rows, root=ROOT):
    cfg = read("configs/targets/ia64-softmmu.mak", root)
    match = re.search(r"(?m)^TARGET_LONG_BITS=(\d+)$", cfg)
    require(match is not None, "Missing IA-64 target-long width")
    bits = int(match[1])
    require(bits == 64, "Unsupported IA-64 target-long ABI")
    results = {}
    with tempfile.TemporaryDirectory(prefix="ia64-lean-helper-emitters-") as folder:
        directory = Path(folder)
        (directory / "selected-helpers.h").write_text(rows + "\n")
        (directory / "emitters.c").write_text(fixture(bits, root))
        for host, target in HOSTS.items():
            for kind, prefix in (("wrappers", "gen_helper_"), ("metadata", "helper_info_")):
                path = directory / f"{host}-{kind}.json"
                with path.open("w") as output:
                    subprocess.run(
                        ["clang", f"--target={target}", "-ffreestanding", "-std=gnu11",
                         "-Werror", "-fsyntax-only", "-I", str(root / "include"), "-I", folder,
                         "-Xclang", "-ast-dump=json", "-Xclang", f"-ast-dump-filter={prefix}",
                         str(directory / "emitters.c")],
                        stdout=output, check=True)
                results[host, kind] = collect(path, {prefix + name for name in records}, kind)
    return results


def call_layouts(root=ROOT):
    """Project the actual numbered entry points through their callN boundary."""
    tcg = read("tcg/tcg.c", root)
    header = read("include/tcg/tcg.h", root)
    require(compact(function(header, "tcgv_i32_temp")) == "return(void*)tcg_ctx+(uintptr_t)v;",
            "Unsupported TCG handle-to-temp context conversion")
    for kind in ("i64", "i128", "ptr"):
        require(compact(function(header, f"tcgv_{kind}_temp")) ==
                "returntcgv_i32_temp((TCGv_i32)v);", f"Unsupported conversion for {kind}")
    layouts = []
    for arity in range(8):
        name = f"tcg_gen_call{arity}"
        body = compact(function(tcg, name))
        if arity < 2:
            passing = "NULL" if arity == 0 else "&t1"
            require(body == f"tcg_gen_callN(func,info,ret,{passing});",
                    f"Unexpected forwarding body {name}")
            indexes = list(range(arity))
        else:
            parsed = re.fullmatch(
                rf"TCGTemp\*args\[{arity}\]=\{{((?:t\d+,)*t\d+)\}};"
                r"tcg_gen_callN\(func,info,ret,args\);", body)
            require(parsed is not None, f"Unexpected forwarding body {name}")
            indexes = [int(item[1:]) - 1 for item in parsed[1].split(",")]
            require(sorted(indexes) == list(range(arity)), f"Invalid argument array in {name}")
        layouts.append(indexes)
    return layouts


def list_term(items):
    return "[" + ", ".join(items) + "]"


def tuple_term(items):
    return "⟨" + ", ".join(items) + "⟩"


def operand_term(operand):
    return tuple_term([str(operand.parameter), "." + operand.conversion])


def wrapper_term(wrapper, meta, layout):
    meta_term = tuple_term([
        *(json.dumps(value) for value in (meta.record, meta.target, meta.prototype, meta.label)),
        str(meta.type_mask), str(meta.flags),
    ])
    return tuple_term([
        str(wrapper.call_arity), json.dumps(wrapper.target_metadata),
        json.dumps(wrapper.passed_metadata),
        list_term("." + type_.removeprefix("TCGv_") for type_ in wrapper.params),
        "none" if wrapper.result is None else "some " + operand_term(wrapper.result),
        list_term(operand_term(wrapper.inputs[index]) for index in layout),
        meta_term,
    ])


def contract(name, *, qualified=False):
    ns = "IA64HelperEmitters." if qualified else ""
    return f"""∀ (host : {ns}Host) {{State : Type}} (base : BitVec 64)
  (handles : Nat → BitVec 64) (callN : {ns}Call → State → State) (state : State),
  {ns}emit ({ns}compiled_{name} host) base handles callN state =
  {ns}emit ({ns}expected {ns}declared_{name}) base handles callN state"""


def lean_module(records, compiled, layouts):
    lines = [(HERE / "Proof.lean.inc").read_text(), "namespace IA64HelperEmitters"]
    for name, (ret, args, flags) in records.items():
        wanted = tuple_term([json.dumps(name), "." + LEAN_TYPES.get(ret, ret),
                             list_term("." + LEAN_TYPES.get(arg, arg) for arg in args), str(flags)])
        lines.append(f"def declared_{name} : Declaration := {wanted}")
        lines.append(f"def compiled_{name} : Host → Wrapper")
        for host in HOSTS:
            wrapper = compiled[host, "wrappers"][name]
            meta = compiled[host, "metadata"][name]
            term = wrapper_term(wrapper, meta, layouts[wrapper.call_arity])
            lines.append(f"  | .{host} => {term}")
        lines.append(f"""theorem gen_helper_{name} : {contract(name)} := by
  exact allInputs declared_{name} (compiled_{name} .amd64) (compiled_{name} .aarch64)
    (by decide) (by decide)
""")
    lines.append("end IA64HelperEmitters")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--production-ast", type=Path,
                        help="also compare with Clang JSON dumps from actual configured builds")
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    records, rows = declarations()
    results = ast_projection(records, rows)
    layouts = call_layouts()
    if args.production_ast:
        for host in HOSTS:
            for kind, prefix in (("wrappers", "gen_helper_"), ("metadata", "helper_info_")):
                path = args.production_ast / f"{host}-{kind}.json"
                actual = collect(path, {prefix + name for name in records}, kind)
                require(actual == results[host, kind],
                        f"{host} {kind} differs from the actual QEMU build")
    source = lean_module(records, results, layouts)
    if args.emit_lean:
        args.emit_lean.write_text(source)
        return
    with tempfile.TemporaryDirectory(prefix="ia64-lean-helper-emitters-") as folder:
        proof = Path(folder) / "Helpers.lean"
        proof.write_text(source)
        subprocess.run(["lake", "env", "lean", "-DwarningAsError=true", str(proof)],
                       cwd=HERE.parent, check=True)
    reference = " including production AST comparison" if args.production_ast else ""
    print(f"Helper emitters: {len(records)} AMD64/AArch64 wrapper contracts{reference}")


if __name__ == "__main__":
    main()
