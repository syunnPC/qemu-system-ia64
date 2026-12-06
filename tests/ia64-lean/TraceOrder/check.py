#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check cacheable memory-order graphs and native fence emission at generic TCG."""

import argparse
from hashlib import sha256
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parent
sys.path.insert(0, str(PROJECT))
sys.path.insert(0, str(PROJECT / "Memory"))

from Memory.fused import check_decoder, check_source
from Ordering.fence_emission import generate as generate_fence_emission
from TraceOrder.generic_order import generate as generate_generic_order
from Ordering.check import (
    cases,
    check_helper_fallback,
    check_optimizer,
    check_translator_paths,
    check_witness_bodies,
    compact,
    conventional_masks,
    define,
    function,
    mask_value,
    one_barrier,
    read,
    require,
    switches,
    verify_parallel_scope,
)


def check_barrier_stream(system):
    """Bind the barrier and reset cases of the common optimizer pass."""
    sources = {
        "tcg/tcg-op.c": {
            "tcg_gen_mb": "51501112619db7f3bb98c75582e11b566307780d307257c8a725c5df64574f81",
        },
        "tcg/optimize.c": {
            "tcg_optimize": "81937eedb96fa253b4750b76c3d4b71e0d6684898ba3d403292185d85ae91156",
            "fold_brcond": "d139ef9c37481737dc5adf565ac99943a2cbafdd398c803077743f367914ebbf",
            "fold_call": "57b031b21434e88ee9738ce1cf81dcf7ab1d0bee1f6b2f0478b19dd4e2c3754d",
            "finish_bb": "02c37fb579a0fcaa79abc844346ebbd0e34be15ed7c9ea1a7fcc395e5e3f8e5f",
            "finish_ebb": "59c5ee41f9f5084d8cc758c7ee83380359e44cbd243b9a424af6382d371f331f",
            "fold_qemu_ld_1reg": "e1270d60ae6e47da459ab9264977f2d6d72b317934b52f3c1a5ecc08a3f7a2d6",
            "fold_qemu_ld_2reg": "a7b21fcb05320f2275119cf731ef1890b64633e3bee8838d2c028fcbd971f3a4",
            "fold_qemu_st": "1ef96e0f21b81380ecd5a88caa9bb8b6a4dd90c8b7682cd2e917661b5c2dfe7b",
        },
    }
    for path, functions in sources.items():
        source = read(path)
        for name, digest in functions.items():
            body = compact(function(source, name))
            require(sha256(body.encode()).hexdigest() == digest, f"Unexpected TCG barrier path in {name}")
    fences = cases(switches(function(system, "ia64_gen_system"))[0][2])
    require(compact(fences["MF_A"]) == compact(fences["MF"]), "MF.A changed TCG mask")


def ir_mappings(system):
    check_barrier_stream(system)
    check_witness_bodies()
    translator = read("target/ia64/translate/translate.c")
    check_translator_paths(translator, read("target/ia64/translate/gen-memory.c"))
    check_optimizer(read("tcg/optimize.c"))
    verify_parallel_scope()
    values = {name: int(number, 16) for name, number in re.findall(
        r"(TCG_(?:MO|BAR)_\w+)\s*=\s*(0x[\da-fA-F]+)", read("include/tcg/tcg-mo.h"))}
    values |= {name: mask_value(define(translator, name), values)
               for name in ("IA64_TCG_MO_ACQUIRE", "IA64_TCG_MO_RELEASE")}
    default = re.search(r"\.guest_default_memory_order\s*=\s*([^,]+)",
                        read("target/ia64/cpu.c"))
    require(default is not None, "Missing IA-64 TCG default ordering contract")
    requests = conventional_masks(read("tcg/tcg-op-ldst.c"), values)
    mf = cases(switches(function(system, "ia64_gen_system"))[0][2])["MF"]
    match = re.fullmatch(r"tcg_gen_mb\(([^()]+)\);break;", compact(mf))
    require(match is not None, "Unsupported mf emission")
    return {
        "ldLd": values["TCG_MO_LD_LD"], "stLd": values["TCG_MO_ST_LD"],
        "ldSt": values["TCG_MO_LD_ST"], "stSt": values["TCG_MO_ST_ST"],
        "allPairs": values["TCG_MO_ALL"], "sc": values["TCG_BAR_SC"],
        "guestDefault": mask_value(default[1], values),
        "acquire": one_barrier(translator, "ia64_gen_memory_acquire", "mem_acquire", values),
        "release": one_barrier(translator, "ia64_gen_memory_release", "mem_release", values),
        "defaultLoad": requests["ld"],
        "defaultStore": requests["st"],
        "runtimeLoad": check_helper_fallback(values),
        "fence": mask_value(match[1], values),
    }


def generate(system, *, include_fence_emission=True):
    mappings = ir_mappings(system)
    result = [
        "import TraceOrder.Forward",
        "import Ordering.Spec",
        "import Memory.Fused",
        "set_option warningAsError true",
        "namespace TraceOrder.Lowering",
    ]
    for name, value in mappings.items():
        result.append(f"def {name} : BitVec 8 := {value}")
    result.append("end TraceOrder.Lowering")
    for file in ("Lowering.lean.inc", "Examples.lean.inc", "ForwardExamples.lean.inc",
                 "ByteExamples.lean.inc", "Barrier.lean.inc"):
        result.append((HERE / file).read_text(encoding="utf-8"))
    result.append(generate_generic_order())
    if include_fence_emission:
        result.append(generate_fence_emission(PROJECT.parents[1]))
        result.append((HERE / "FwbFamily.lean.inc").read_text(encoding="utf-8"))
    return "\n".join(result)


def run(source):
    with tempfile.TemporaryDirectory(prefix="ia64-trace-order-") as temporary:
        module = Path(temporary) / "TraceProof.lean"
        module.write_text(source, encoding="utf-8")
        return subprocess.run(["lake", "env", "lean", str(module)], cwd=PROJECT,
                              check=False, capture_output=True, text=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--mutation-test", action="store_true")
    args = parser.parse_args()
    system = read("target/ia64/translate/gen-system.c")
    subprocess.run(["lake", "build", "+TraceOrder.Forward", "+Ordering.Spec", "+Memory.Fused"],
                   cwd=PROJECT, check=True, stdout=subprocess.DEVNULL)
    source = generate(system)
    emulator_source = PROJECT.parents[1]
    check_source(emulator_source)
    check_decoder(emulator_source)
    if args.emit_lean:
        args.emit_lean.write_text(source, encoding="utf-8")
        return
    result = run(source)
    if result.returncode != 0:
        parser.exit(1, result.stdout + result.stderr)
    print("TraceOrder: common barrier coalescing preserves cut order and mask intervals")
    print("TraceOrder: finite coherent-WB graphs compose with emitted TCG pair masks")
    print("TraceOrder: pending own stores preserve the published release/acquire rules")
    print("TraceOrder: overlapping widths share one read time and one publication time per write")
    print("COUNTEREXAMPLE ordering:tcg-narrow-cmpxchg-rel")
    if args.mutation_test:
        fence = "tcg_gen_mb(TCG_MO_ALL);"
        if system.count(fence) != 1:
            parser.exit(1, "TraceOrder: could not locate mf barrier for mutation\n")
        weakened = run(generate(system.replace(fence, "tcg_gen_mb(TCG_MO_LD_LD);"),
                                include_fence_emission=False))
        if weakened.returncode == 0 or "prover found a counterexample" not in weakened.stdout:
            parser.exit(1, "TraceOrder: weakened mf did not falsify the pair theorem\n"
                        + weakened.stdout + weakened.stderr)
        print("TraceOrder: Lean rejected an mf with missing load/store pair edges")
        correct = ("queuedImage 0 3 1 1 := by\n"
                   "  exact .forwarded 2 (by queue_decide) (by queue_decide) rfl")
        incorrect = correct.replace("0 3 1 1", "0 3 1 2").replace(".forwarded 2", ".forwarded 1")
        require(source.count(correct) == 1, "could not locate youngest-store proof for mutation")
        older = run(source.replace(correct, incorrect))
        if older.returncode == 0 or "is false" not in older.stdout:
            parser.exit(1, "TraceOrder: selecting the older pending store passed\n"
                        + older.stdout + older.stderr)
        print("TraceOrder: Lean rejected selecting an older pending same-vCPU store")
        expected = ("theorem earlyHigh : IRValue overlap clock image 1 2 1 0 :=\n"
                    "  .initial (by byte_decide) (by byte_decide)")
        premature = ("theorem earlyHigh : IRValue overlap clock image 1 2 1 0xff :=\n"
                     "  .published 0 (by byte_decide) (by byte_decide) rfl")
        require(source.count(expected) == 1, "could not locate mixed-width rule for mutation")
        early = run(source.replace(expected, premature))
        if early.returncode == 0 or "is false" not in early.stdout:
            parser.exit(1, "TraceOrder: using a not-yet-published high byte passed\n"
                        + early.stdout + early.stderr)
        print("TraceOrder: Lean rejected reading a high byte before its write publishes")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
