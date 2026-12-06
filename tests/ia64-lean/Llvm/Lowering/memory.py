#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check alignment and value projections from the emitted LLVM RAM code."""

import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))

from Llvm.guard import ROOT, run_lean
from FullDecode.cast import need

BACKEND = ROOT / "contrib/ia64-llvm"
WIDTHS = {"LD1": 1, "LD2": 2, "LD4": 4, "LD8": 8, "ST1": 1, "ST2": 2, "ST4": 4, "ST8": 8}
IR_VALUE = r"%[-A-Za-z0-9_.]+"
ORDER = {key: index for index, key in enumerate(("unordered", "monotonic", "acquire",
                                                 "release", "acq_rel", "seq_cst"))}


def emitted_ir(source):
    clang = shlex.split(os.environ.get("CLANG", "clang"))
    config = shlex.split(os.environ.get("LLVM_CONFIG", "llvm-config"))
    flags = shlex.split(subprocess.check_output([*config, "--cflags"], text=True))
    libs = shlex.split(subprocess.check_output([*config, "--ldflags", "--libs", "core",
                                               "--system-libs"], text=True))
    with tempfile.TemporaryDirectory(prefix="ia64-llvm-memory-ir-") as temporary:
        path = Path(temporary)
        (path / "lower.c").write_text(source, encoding="utf-8")
        exe = path / "record"
        command = [*clang, "-O2", "-std=c11", "-ffunction-sections", "-I", str(path),
                   "-I", str(BACKEND), "-I", str(ROOT), *flags,
                   str(HERE / "memory.c"), str(BACKEND / "frontend.c"),
                   str(ROOT / "target/ia64/decode/decode.c"), "-Wl,--gc-sections",
                   *libs, "-o", str(exe)]
        subprocess.run(command, check=True)
        return subprocess.check_output([str(exe)], encoding="utf-8")


def capture(pattern, text, detail):
    found = re.search(pattern, text, re.M)
    need(found is not None, f"unrecognized {detail} LLVM IR")
    return found


def register_get(body, value):
    ptr, = capture(rf"^  {value} = load i64, ptr ({IR_VALUE}),", body, "GR read").groups()
    offset, = capture(rf"^  {ptr} = getelementptr i8, ptr %0, i64 (\d+)$",
                      body, "GR read address").groups()
    return int(offset)


def project(opcode, body):
    load = opcode.startswith("LD")
    block = "read" if load else "write"
    ir = capture(rf"^{block}:.*\n((?:  .*\n)+)", body, block)[1]
    tag_pattern = rf"^  {IR_VALUE} = load atomic i(\d+), ptr {IR_VALUE} (\w+), align (\d+)$"
    read_pattern = rf"^  ({IR_VALUE}) = load atomic i(\d+), ptr {IR_VALUE} (\w+), align (\d+)$"
    write_pattern = rf"^  store atomic i(\d+) ({IR_VALUE}), ptr {IR_VALUE} (\w+), align (\d+)$"
    raw = capture(read_pattern if load else write_pattern, ir, f"{opcode} data access")
    need(len(re.findall(r"\b(?:load|store) atomic\b", body)) == 2,
         f"unexpected atomic memory access in {opcode}")
    tag = re.findall(tag_pattern, body.replace(ir, "", 1), re.M)
    need(len(tag) == 1, f"unrecognized {opcode} TLB tag access")
    tag_width, tag_order, tag_align = tag[0]

    align = re.search(rf"^  ({IR_VALUE}) = and i64 ({IR_VALUE}), (\d+)\n"
                      rf"  ({IR_VALUE}) = icmp (eq|ne) i64 \1, 0\n"
                      rf"  br i1 \4, label %(aligned|retry), label %(aligned|retry)$", body, re.M)
    if align:
        _, addr, mask, _, condition, yes, no = align.groups()
        need(yes != no and register_get(body, addr) == 64, "unexpected LLVM alignment operand")
        aligned = f"((address &&& {mask}#64) {'==' if (condition == 'eq') == (yes == 'aligned') else '!='} 0)"
    else:
        need("aligned:" not in body, "unrecognized LLVM memory alignment branch")
        aligned = "true"

    if load:
        value, width, order, alignment = raw.groups()
        stored, ptr = capture(rf"^  store i64 ({IR_VALUE}), ptr ({IR_VALUE}),",
                              ir, "load GR commit").groups()
        offset, = capture(rf"^  {ptr} = getelementptr i8, ptr %0, i64 (\d+)$",
                          ir, "load GR commit address").groups()
        if stored == value and width == "64":
            converted = "input"
        else:
            extension, = capture(rf"^  {stored} = (zext|sext) i{width} {value} to i64$",
                                 ir, "load GR extension").groups()
            method = "zeroExtend" if extension == "zext" else "signExtend"
            converted = f"(input.truncate {width}).{method} 64"
    else:
        width, value, order, alignment = raw.groups()
        if width != "64":
            source, = capture(rf"^  {value} = trunc i64 ({IR_VALUE}) to i{width}$",
                              ir, "store GR truncation").groups()
        else:
            source = value
        offset = register_get(body, source)
        converted = f"(input.truncate {width}).zeroExtend 64"

    return (f"({aligned}, {converted}, ({width}, {alignment}, {ORDER[order]}), "
            f"({tag_width}, {tag_align}, {ORDER[tag_order]}), {offset})")


def generate(source, witness=None):
    ir = emitted_ir(source)
    regions = dict(re.findall(r"^define i32 @(\w+)\([^\n]*\) \{\n(.*?)^\}", ir, re.M | re.S))
    need(regions.keys() == WIDTHS.keys(), "missing emitted LLVM memory form")
    lines = [
        "import Std.Tactic.BVDecide",
        "namespace LlvmRam",
        "set_option linter.unusedVariables false",
        "abbrev Observation := Bool × BitVec 64 × (Nat × Nat × Nat) × (Nat × Nat × Nat) × Nat",
    ]
    for opcode, size in WIDTHS.items():
        actual = project(opcode, regions[opcode])
        load = opcode.startswith("LD")
        expected = (f"(address % {size}#64 == 0, (input.extractLsb' 0 {size * 8}).zeroExtend 64, "
                    f"({size * 8}, {size}, {ORDER['acquire' if load else 'release']}), "
                    f"(64, 8, {ORDER['acquire']}), {72 if load else 80})")
        lines.extend([
            f"def emitted{opcode} (address input : BitVec 64) : Observation := {actual}",
            f"def spec{opcode} (address input : BitVec 64) : Observation := {expected}",
        ])
        if witness is None:
            lines.extend([
                f"theorem matches{opcode} (address input : BitVec 64) :",
                f"    emitted{opcode} address input = spec{opcode} address input := by",
                f"  simp [emitted{opcode}, spec{opcode}] <;> bv_decide",
            ])
    if witness is not None:
        opcode, address, value = witness
        lines.append(f"theorem mutationWitness : emitted{opcode} {address} {value} ≠ "
                     f"spec{opcode} {address} {value} := by decide")
    lines.append("end LlvmRam")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--mutation-test", action="store_true")
    parser.add_argument("--coverage", action="store_true")
    args = parser.parse_args()
    if args.coverage:
        print(json.dumps({f"llvm:{op}": "Direct LLVM RAM alignment, transfer width, value and IR ordering"
                          for op in WIDTHS}, sort_keys=True))
        return
    source = (BACKEND / "lower.c").read_text(encoding="utf-8")
    lean = generate(source)
    if args.emit_lean is not None:
        args.emit_lean.write_text(lean, encoding="utf-8")
        return
    result = run_lean(lean)
    need(result.returncode == 0, result.stdout + result.stderr)
    print("LLVM RAM: aligned direct loads and stores at 1, 2, 4 and 8 bytes passed")
    if args.mutation_test:
        mutations = {
            "weaken data load ordering": (
                "LLVMSetOrdering(v, LLVMAtomicOrderingAcquire)",
                "LLVMSetOrdering(v, LLVMAtomicOrderingMonotonic)",
                ("LD1", 0, 0),
            ),
            "sign-extend loaded value": (
                "LLVMBuildZExt(b, v, l->i64", "LLVMBuildSExt(b, v, l->i64", ("LD1", 0, 128),
            ),
            "skip an alignment bit": (
                "addr, constant(l, size - 1)", "addr, constant(l, (size - 1) >> 1)", ("LD2", 1, 0),
            ),
        }
        for reason, (old, new, witness) in mutations.items():
            need(source.count(old) == 1, f"missing memory IR mutation target: {reason}")
            result = run_lean(generate(source.replace(old, new), witness))
            need(result.returncode == 0,
                 f"Lean did not refute memory IR mutation to {reason}:\n{result.stdout}{result.stderr}")
            print(f"LLVM RAM: Lean refuted mutation to {reason}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
