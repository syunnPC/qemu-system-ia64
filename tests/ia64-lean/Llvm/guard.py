#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Prove the LLVM instruction gate against its region selection policy."""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))

from FullDecode.check import lift_definition
from FullDecode.bits import Bits
from FullDecode.cast import Frame, Machine, Pointer, Record, Ref, need

GUARD = "contrib/ia64-llvm/insn.h"
OPERANDS = "target/ia64/decode/operand.h"
OPCODE = "target/ia64/decode/opcode.h"
CATALOG = "target/ia64/decode/opcode.inc"
HOSTS = ("x86_64-linux-gnu", "aarch64-linux-gnu")

# The allowed opcode families are the independent region compiler policy.
# All unlisted opcodes must take the rejection branch, including ILLEGAL.
FAMILIES = {
    "requireNop input": "NOP",
    "requireLoad input": "LD1 LD2 LD4 LD8",
    "requireStore input": "ST1 ST2 ST4 ST8",
    "requireCompare input": """
        CMP_EQ CMP_LT CMP_LTU CMP_EQ_IMM CMP_LT_IMM CMP_LTU_IMM
        CMP4_EQ CMP4_LT CMP4_LTU CMP4_EQ_IMM CMP4_LT_IMM CMP4_LTU_IMM
    """,
    "requireDestination input": """
        ADD ADD_ONE SUB SUB_ONE SUB_IMM ADDS ADDL AND ANDCM OR XOR
        AND_IMM ANDCM_IMM OR_IMM XOR_IMM ADDP4 ADDP4_IMM SHLADDP4
        SHRP_IMM SHLADD SHL SHR SHRU SHL_IMM SHR_IMM SHRU_IMM
        EXTR EXTRU DEPZ DEPZ_IMM DEP DEP_IMM SXT1 SXT2 SXT4 ZXT1
        ZXT2 ZXT4 MIX4_L MIX4_R GETF_SIG
    """,
}
ENTRY = "guardEntry input"

INSTRUCTION = {
    "opcode": ("opcode", 32), "encoding_class": ("encoding", 32),
    "pred_update": ("predUpdate", 32), "qp": ("qp", 8), "valid": ("valid", 1),
    "mem_acquire": ("acquire", 1), "mem_release": ("release", 1),
    "imm_base_update": ("immUpdate", 1), "reg_base_update": ("regUpdate", 1),
}
VIEWS = {
    "decoder": ("IA64DecodedOperands", ("r1", "r3", "p1", "p2")),
    "common": ("IA64CommonOperands", ("destination",)),
    "integer": ("IA64IntegerOperands", ("predicate1", "predicate2")),
    "memory": ("IA64MemoryOperands", ("destination", "base")),
}
LAYOUT = {f"{view}_{field}": (record, field)
          for view, (record, fields) in VIEWS.items() for field in fields}
INPUTS = dict(INSTRUCTION.values())
INPUTS.update(dict.fromkeys(VIEWS["decoder"][1], 8))
INPUT_DECLS = " ".join(f"({name} : BitVec {width})" for name, width in INPUTS.items())
GUARD_ARGS = " ".join("input." + name for name in INPUTS if name != "opcode")
GUARD_INPUT = "structure GuardInput where\n" + "\n".join(
    f"  {name} : BitVec {width}" for name, width in INPUTS.items() if name != "opcode"
)
ACTUAL = f"""def cSupport (opcode : BitVec 32) (input : GuardInput) : Bool :=
  cSupportBits opcode {GUARD_ARGS}"""

# Interleave equal-width operand pairs, so equality uses a small decision DAG.
ORDER = {name: (index, 0) for index, name in enumerate(INPUTS)}
ORDER["r3"] = (ORDER["r1"][0], 1)
ORDER["p2"] = (ORDER["p1"][0], 1)


def rank(bit):
    variable, index = bit
    group, tie = ORDER[variable]
    return group, -index, tie


def get_ast(work, host, source):
    unit = work / "guard.c"
    header = work / "insn.h"
    header.write_text(source, encoding="utf-8")
    unit.write_text('#include "insn.h"\n' + layout_probe(), encoding="utf-8")
    return clang_ast(unit, host)


def layout_probe():
    fields = "".join(f"  layout_{key} = (int)offsetof({record}, {field}),\n"
                     for key, (record, field) in LAYOUT.items())
    return "enum GuardLayout {\n" + fields + "};\n"


def clang_ast(unit, host, *extra):
    clang = shlex.split(os.environ.get("CLANG", "clang"))
    command = [*clang, f"--target={host}", "-ffreestanding", "-std=c11", "-I", str(ROOT), *extra,
               "-fsyntax-only", "-Xclang", "-ast-dump=json", str(unit)]
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    need(result.returncode == 0, result.stderr)
    return json.loads(result.stdout)


def instruction_fields(machine):
    # Use actual enum definitions and offsets from Clang. The union's
    # supported members share the same underlying bytes as the decoder view.
    bits = machine.bits
    widths = machine.records["struct Ia64Instruction"]
    variables = {name: bits.word(name, width) for name, width in INPUTS.items()}
    instruction = {}
    for field, (name, width) in INSTRUCTION.items():
        need(machine.integer(widths[field])[0] == width, f"changed width of {field}")
        instruction[field] = variables[name]

    aliases = {machine.enums[f"layout_decoder_{field}"]: variables[field]
               for field in VIEWS["decoder"][1]}
    need(len(aliases) == 4, "decoder operand fields unexpectedly overlap")
    views = {}
    for view, (record, fields) in VIEWS.items():
        view_fields = machine.records[f"struct {record}"]
        for field in fields:
            need(machine.integer(view_fields[field]) == (8, False),
                 f"unsupported LLVM operand representation for {view}.{field}")
        views[view] = Record({field: aliases[machine.enums[f"layout_{view}_{field}"]]
                              for field in fields})
    instruction["operands"] = Record(views)
    return instruction


def lift(work, host, source):
    machine = Machine(get_ast(work, host, source), Bits(rank))
    bits = machine.bits
    states = {"instruction": Record(instruction_fields(machine))}
    frame = Frame(1, states)
    actual = machine.call("ia64_llvm_insn_supported",
                          [Pointer(((1, Ref("instruction")),))], frame)
    need(frame.ram == states and machine.called == {"ia64_llvm_insn_supported"},
         "instruction gate modified state or called another function")
    enums = {key.removeprefix("IA64_OP_"): value for key, value in machine.enums.items()
             if key.startswith("IA64_OP_") and key != "IA64_OP_COUNT"}
    constants = {key: machine.enums["IA64_ENCODING_" + key] for key in ("DEFINED", "IGNORED")}
    constants["NORMAL"] = machine.enums["IA64_PRED_UPDATE_NORMAL"]
    return lift_definition(bits, "cSupportBits", INPUT_DECLS, machine.truth(actual)), enums, constants


def lifted_guard(source):
    with tempfile.TemporaryDirectory(prefix="ia64-llvm-guard-ast-") as temporary:
        host_guards = [lift(Path(temporary), host, source) for host in HOSTS]
    need(host_guards[0] == host_guards[1], "LLVM guard projections differ between AMD64 and AArch64")
    return host_guards[0]


def opcode_claim(opcode, rules):
    requirement = rules.get(opcode)
    expected = f"{requirement} && {ENTRY}" if requirement else "false"
    return f"∀ input, cSupport op_{opcode} input = ({expected})"


def generate(source, *, all_only=False):
    actual, opcodes, constants = lifted_guard(source)
    rules = {}
    for requirement, family in FAMILIES.items():
        for opcode in family.split():
            need(opcode in opcodes and opcode not in rules, f"invalid LLVM policy opcode {opcode}")
            rules[opcode] = requirement
    enum_defs = [f"def code_{key} : BitVec 32 := {value}" for key, value in constants.items()]
    opcode_defs = [f"def op_{key} : BitVec 32 := {value}" for key, value in opcodes.items()]
    gates = []
    for requirement, family in FAMILIES.items():
        choice = " || ".join(f"opcode == op_{opcode}" for opcode in family.split())
        gates.append(f"bif {choice} then {requirement} else")
    expected = ("def expectedSupport (opcode : BitVec 32) (input : GuardInput) : Bool :=\n  ("
                + "\n   ".join(gates) + f" false) && {ENTRY}")
    reduce = ", ".join(["cSupport", "cSupportBits", "expectedSupport", "guardEntry",
                       *[item.split()[0] for item in FAMILIES], *[f"code_{key}" for key in constants],
                       *[f"op_{key}" for key in rules]])
    statement = "∀ opcode input, cSupport opcode input = expectedSupport opcode input"
    proofs = [f"theorem allOpcodes : {statement} := by\n"
              "  intro opcode input\n  cases input\n"
              f"  simp only [{reduce}]\n  bv_decide"]
    if not all_only:
        for key in opcodes:
            proofs.append(f"theorem exact_{key} : {opcode_claim(key, rules)} := by\n"
                          "  intro input\n  rw [allOpcodes]\n  rfl")
    return "\n\n".join(["import Std.Tactic.BVDecide", "namespace LlvmGuard", "set_option maxRecDepth 8192",
                         "set_option maxHeartbeats 4000000",
                         *enum_defs, *opcode_defs, GUARD_INPUT,
                         (HERE / "GuardSpec.lean.inc").read_text(),
                         actual, ACTUAL, expected, *proofs, "end LlvmGuard"]), opcodes, rules, statement


def registry(source):
    _, opcodes, rules, all_claim = generate(source)
    sources = [GUARD, OPERANDS, OPCODE, CATALOG]
    header = "# SPDX-License-Identifier: GPL-2.0-or-later\n# Generated by Llvm/guard.py --write-ledger\n"
    proofs = [header, "[source]"]
    proofs += [f'"{name}" = "{sha256((ROOT / name).read_bytes()).hexdigest()}"' for name in sources]
    contracts = [header]
    bindings = {f"llvm-guard:{key}": (f"exact_{key}", opcode_claim(key, rules))
                for key in opcodes}
    bindings[f"function:{GUARD}:ia64_llvm_insn_supported"] = ("allOpcodes", all_claim)
    for key, (theorem, claim) in bindings.items():
        proofs.extend(["", f'[proof."{key}"]', f'theorem = "LlvmGuard.{theorem}"',
                       f"sources = {json.dumps(sources)}"])
        contracts.extend(["", f'[contract."{key}"]', 'check = "llvm-guard"',
                          'module = "Llvm.GuardImplementation"',
                          f'statement = """open LlvmGuard in {claim}"""'])
    (HERE / "proofs.toml").write_text("\n".join(proofs) + "\n", encoding="utf-8")
    (HERE / "contracts.toml").write_text("\n".join(contracts) + "\n", encoding="utf-8")


def run_lean(proof):
    with tempfile.TemporaryDirectory(prefix="ia64-llvm-guard-lean-") as temporary:
        module = Path(temporary) / "Guard.lean"
        module.write_text(proof, encoding="utf-8")
        return subprocess.run(["lake", "env", "lean", "-DwarningAsError=true", str(module)],
                              cwd=HERE.parent, capture_output=True, text=True, check=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--mutation-test", action="store_true")
    parser.add_argument("--write-ledger", action="store_true")
    args = parser.parse_args()
    source = (ROOT / GUARD).read_text(encoding="utf-8")
    if args.write_ledger:
        registry(source)
        return
    proof, opcodes, rules, _ = generate(source)
    if args.emit_lean is not None:
        args.emit_lean.write_text(proof, encoding="utf-8")
        return
    result = run_lean(proof)
    need(result.returncode == 0, result.stdout + result.stderr)
    print(f"LLVM guard: {len(rules)} eligibility rules and {len(opcodes) - len(rules)} fallback cases "
          "passed for AMD64 and AArch64")
    if args.mutation_test:
        mutations = {
            "predicate bypass": ("!insn->valid || insn->qp ||", "!insn->valid ||"),
            "non-NOP ignored encoding": ("insn->opcode == IA64_OP_NOP", "true"),
            "load destination/base alias": ("mem->base && mem->base != mem->destination", "mem->base"),
            "register-update stores": ("!insn->reg_base_update && ", ""),
            "parallel predicate update": ("insn->pred_update == IA64_PRED_UPDATE_NORMAL &&", "true &&"),
            "zero GR destination": ("destination != 0", "destination == 0"),
            "fallback opcode admitted": ("default:\n        return false;", "default:\n        return true;"),
        }
        for description, (old, new) in mutations.items():
            need(source.count(old) == 1, f"missing LLVM guard mutation target: {description}")
            mutated, _, _, _ = generate(source.replace(old, new), all_only=True)
            result = run_lean(mutated)
            need(result.returncode != 0 and "counterexample" in result.stdout,
                 f"Lean did not refute the {description} mutation:\n{result.stdout}{result.stderr}")
            print(f"LLVM guard: Lean refuted {description}")


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        raise SystemExit(str(error)) from None
