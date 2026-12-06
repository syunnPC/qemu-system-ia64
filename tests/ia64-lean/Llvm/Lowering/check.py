#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check LLVM NOP lowering and general register cache effects."""

import argparse
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))

from Llvm.guard import (
    GUARD_ARGS, GUARD_INPUT, HOSTS, INPUT_DECLS, ROOT, clang_ast, instruction_fields,
    layout_probe, lift_definition, rank as guard_rank, run_lean,
)
from FullDecode.bits import Bits
from FullDecode.cast import Array, Frame, Machine, Pointer, Record, Ref, need

LOWER = "contrib/ia64-llvm/lower.c"
WRITE_PARAMETERS = "(reg : BitVec 7) (sof : BitVec 8) (written : BitVec 128) (dirtyLo dirtyHi : BitVec 64)"
WRITE_ARGS = "reg sof written dirtyLo dirtyHi"


def rank(bit):
    name, index = bit
    if name == "slotIndex":
        return -2, -index, 0
    if name in ("reg", "sof"):
        return -1, -index, int(name == "sof")
    if name in ("written", "dirtyLo", "dirtyHi"):
        return 20 + ("written", "dirtyLo", "dirtyHi").index(name), -index, 0
    return guard_rank(bit)


def llvm_headers():
    config = shlex.split(os.environ.get("LLVM_CONFIG", "llvm-config"))
    result = subprocess.run([*config, "--includedir"], capture_output=True, text=True, check=False)
    need(result.returncode == 0, result.stderr)
    return result.stdout.strip()


def ast(source, work, host, headers):
    unit = work / "lowering.c"
    # LLVM's data-types header delegates to host libc. These slot functions
    # only need Clang's freestanding standard integer types.
    unit.write_text(f'#line 1 "{LOWER}"\n' + source + "\n" + layout_probe(), encoding="utf-8")
    include = ROOT / "contrib/ia64-llvm"
    return clang_ast(unit, host, "-include", "stdint.h", "-D", "LLVM_C_DATATYPES_H",
                     "-I", str(include), "-I", headers)


def call(function, machine, values, *args):
    frame = Frame(1, values)
    output = machine.call(function, args, frame)
    return output, frame.ram


def address(target):
    return Pointer(((1, Ref(target)),))


def lift_write_gr(machine):
    bits = machine.bits
    lower_fields = machine.records["struct Lower"]
    code_fields = machine.records["struct IA64LLVMCode"]
    need(lower_fields["gr"] == "LLVMValueRef[128]" and
         lower_fields["gr_written"] in {"bool[128]", "_Bool[128]"}
         and code_fields["dirty"] == "uint64_t[2]", "changed LLVM register cache representation")
    old_cache = tuple(address(f"cached{index}") for index in range(128))
    previous_writes = Array(tuple((bit,) for bit in bits.word("written", 128)))
    dirty_lo, dirty_hi = (bits.word(key, 64) for key in ("dirtyLo", "dirtyHi"))
    old_code = Record({"sof": bits.word("sof", 8), "dirty": Array((dirty_lo, dirty_hi))})
    lower = Record({"gr": Array(old_cache), "gr_written": previous_writes, "code": address("code")})
    updated = address("newValue")
    _, after = call("write_gr", machine, {"lower": lower, "code": old_code},
                    address("lower"), bits.cast(bits.word("reg", 7), 32), updated)
    result = after["lower"].fields
    new_code = after["code"].fields
    need(result["code"] == address("code"), "GR write changed code object identity")
    selection = []
    for index, value in enumerate(result["gr"].elements):
        permitted = {Ref(f"cached{index}"), Ref("newValue")}
        need(all(ref in permitted for _, ref in value.targets) and
             bits.any(guard for guard, _ in value.targets) == 1,
             f"GR write changed an unrelated cache value at r{index}")
        selection.append(bits.any(guard for guard, ref in value.targets if ref == Ref("newValue")))
    written = tuple(bit for (bit,) in result["gr_written"].elements)
    dirty0, dirty1 = new_code["dirty"].elements
    return [lift_definition(bits, f"cWrite{key}", WRITE_PARAMETERS, value) for key, value in (
        ("Mask", tuple(selection)), ("Written", written), ("DirtyLo", dirty0),
        ("DirtyHi", dirty1), ("Sof", new_code["sof"]),
    )]


def lift(work, host, headers, source):
    machine = Machine(ast(source, work, host, headers), Bits(rank))
    bits = machine.bits
    insn = instruction_fields(machine)
    insn["opcode"] = bits.constant(machine.enums["IA64_OP_NOP"], 32)

    # The selected path must leave both inputs untouched without calling an
    # IR builder. Unrelated Lower fields are intentionally unavailable.
    states = {"insn": Record(insn), "lower": Record({})}
    index = bits.word("slotIndex", 32)
    accepted, after = call("lift_slot", machine, states, address("lower"), address("insn"),
                           index)
    need(after == states and machine.called == {"lift_slot", "ia64_llvm_insn_supported"},
         "NOP preflight changed lowering state or invoked an unexpected function")

    sof_type = machine.records["struct IA64LLVMCode"]["sof"]
    need(machine.integer(sof_type) == (8, False), "changed stacked-frame size representation")
    sof = bits.word("sof", 8)
    reg = bits.word("reg", 32)
    frame = {"lower": Record({"code": address("code")}), "code": Record({"sof": sof})}
    _, after = call("require_gr", machine, frame, address("lower"), reg)
    next_sof = after["code"].fields["sof"]
    need(after == (frame | {"code": Record({"sof": next_sof})}) and
         machine.called == {"lift_slot", "ia64_llvm_insn_supported", "require_gr"},
         "stacked-register check modified unrelated state")

    values = {name: machine.enums["IA64_ENCODING_" + name] for name in ("DEFINED", "IGNORED")}
    values["NORMAL"] = machine.enums["IA64_PRED_UPDATE_NORMAL"]
    code = [
        lift_definition(bits, "cNopBits", INPUT_DECLS + " (slotIndex : BitVec 32)",
                        machine.truth(accepted)),
        lift_definition(bits, "cRequiredFrame", "(reg : BitVec 32) (sof : BitVec 8)", next_sof),
        *lift_write_gr(machine),
    ]
    need(machine.called == {"lift_slot", "ia64_llvm_insn_supported", "require_gr", "write_gr"},
         "GR write invoked unexpected functions")
    return code, values


def generate(source):
    with tempfile.TemporaryDirectory(prefix="ia64-llvm-lowering-") as temporary:
        headers = llvm_headers()
        amd64, aarch64 = [lift(Path(temporary), host, headers, source) for host in HOSTS]
    need(amd64 == aarch64, "LLVM slot lowering projections differ on AMD64 and AArch64")
    definitions, values = amd64
    constants = [f"def code_{key} : BitVec 32 := {value}" for key, value in values.items()]
    write_expected = {
        "Mask": "grWriteMask reg",
        "Written": "written ||| grWriteMask reg",
        "DirtyLo": "(dirtyAfterWrite reg dirtyLo dirtyHi).truncate 64",
        "DirtyHi": "(dirtyAfterWrite reg dirtyLo dirtyHi).extractLsb' 64 64",
        "Sof": "requiredFrame (reg.zeroExtend 32) sof",
    }
    write_proofs = [
        f"theorem write{key}Matches {WRITE_PARAMETERS} :\n"
        f"    cWrite{key} {WRITE_ARGS} = ({term}) := by\n"
        f"  simp only [cWrite{key}, grWriteMask, dirtyAfterWrite, requiredFrame]\n  all_goals bv_decide"
        for key, term in write_expected.items()
    ]
    return "\n".join([
        "import Std.Tactic.BVDecide",
        "namespace LlvmLowering",
        "set_option linter.unusedVariables false",
        "set_option maxRecDepth 8192",
        "set_option maxHeartbeats 4000000",
        GUARD_INPUT, *constants,
        (HERE.parent / "GuardSpec.lean.inc").read_text(encoding="utf-8"),
        (HERE / "Spec.lean.inc").read_text(encoding="utf-8"),
        *definitions,
        "def cNop (input : GuardInput) (slotIndex : BitVec 32) : Bool :=",
        f"  cNopBits 0 {GUARD_ARGS} slotIndex",
        "theorem nopAcceptance : ∀ input slotIndex, cNop input slotIndex = nopEligible input := by",
        "  intro input slotIndex",
        "  cases input",
        "  simp only [cNop, cNopBits, nopEligible, requireNop, guardEntry, code_DEFINED, code_IGNORED]",
        "  bv_decide",
        "def cNopStep (input : GuardInput) (slotIndex : BitVec 32) (state : α) : Bool × α :=",
        "  (cNop input slotIndex, state)",
        "theorem nopMatches (α : Type) (input : GuardInput) (slotIndex : BitVec 32) (state : α) :",
        "    cNopStep input slotIndex state = (nopEligible input, state) := by",
        "  simp only [cNopStep, nopAcceptance]",
        "theorem requiredFrameMatches : ∀ reg sof, cRequiredFrame reg sof = requiredFrame reg sof := by",
        "  intro reg sof",
        "  simp only [cRequiredFrame, requiredFrame]",
        "  bv_decide",
        *write_proofs,
        "def cWriteState " + WRITE_PARAMETERS + " : GRWriteState := ⟨" +
        ", ".join(f"cWrite{key} {WRITE_ARGS}" for key in write_expected) + "⟩",
        "theorem writeGrMatches " + WRITE_PARAMETERS + " :",
        f"    cWriteState {WRITE_ARGS} = writeGr {WRITE_ARGS} := by",
        "  simp only [cWriteState, writeGr, " +
        ", ".join(f"write{key}Matches" for key in write_expected) + "]",
        "end LlvmLowering",
    ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--mutation-test", action="store_true")
    parser.add_argument("--coverage", action="store_true")
    args = parser.parse_args()
    if args.coverage:
        print(json.dumps({"llvm:NOP": "Admission and empty per-slot data effects in the LLVM builder"}))
        return
    source = (ROOT / LOWER).read_text(encoding="utf-8")
    lean = generate(source)
    if args.emit_lean is not None:
        args.emit_lean.write_text(lean, encoding="utf-8")
        return
    result = run_lean(lean)
    need(result.returncode == 0, result.stdout + result.stderr)
    print("LLVM lowering: effect-free NOP and stacked-frame requirements passed for AMD64 and AArch64")
    print("LLVM lowering: cache replacement, write tracking and stacked dirty bits passed")
    if args.mutation_test:
        mutations = {
            "reject an eligible NOP at a nonzero slot": (
                "if (op == IA64_OP_NOP) {\n        return true;",
                "if (op == IA64_OP_NOP) {\n        return index == 0;",
            ),
            "off-by-one stacked frame": ("l->code->sof = reg - 31;", "l->code->sof = reg - 32;"),
            "lose a cache write mark": ("l->gr_written[reg] = true;", "l->gr_written[reg] = false;"),
        }
        for description, (old, new) in mutations.items():
            need(source.count(old) == 1, f"missing LLVM slot mutation target: {description}")
            result = run_lean(generate(source.replace(old, new)))
            need(result.returncode != 0 and "counterexample" in result.stdout,
                 f"Lean did not refute mutation to {description}:\n{result.stdout}{result.stderr}")
            print(f"LLVM lowering: Lean refuted mutation to {description}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from None
