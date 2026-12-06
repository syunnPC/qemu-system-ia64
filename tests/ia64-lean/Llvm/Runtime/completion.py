#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check architectural control effects after successful LLVM execution."""

import argparse
from pathlib import Path
import re
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))

from Integer.check import compact, function, matching, stripped
from Llvm.guard import HOSTS, ROOT, clang_ast, lift_definition, run_lean
from Llvm.Runtime.check import CPU, RUNTIME, STATE, declarations, record
from FullDecode.bits import Bits
from FullDecode.cast import Array, Frame, Machine, Pointer, Record, Ref, need

INPUTS = {
    "pc": 64, "bundles": 16, "stop": 1, "fixed": 1, "tbEntry": 1, "oldIp": 64,
    "oldBundle": 64, "psr": 64, "groupStart": 1, "faultSlot": 32,
    "dirtyLo": 64, "dirtyHi": 64, "maskLo": 64, "maskHi": 64,
}
BINDERS = " ".join(f"({name} : BitVec {width})" for name, width in INPUTS.items())
ARGS = " ".join(INPUTS)
RANK = {name: index for index, name in enumerate(INPUTS)}


def input_rank(bit):
    name, index = bit
    if name == "pc":
        return 0, -index, 0
    if name == "bundles":
        return 0, -(index + 4), 1
    if name == "maskLo":
        return RANK["dirtyLo"], -index, 1
    if name == "maskHi":
        return RANK["dirtyHi"], -index, 1
    return RANK[name], -index, 0


def source_success(source):
    body = function(source, "run_region")
    check = re.search(r"if\s*\(result\s*!=\s*IA64_LLVM_COMPLETE\)\s*\{", body)
    need(check is not None, "changed native completion arm")
    before = compact(body[:check.start()])
    need(before.endswith("unsignedresult=run_native(r->code.run,env,mmu);"),
         "changed native result source")
    end = matching(body, check.end() - 1, "{", "}")
    tail = body[end + 1:]
    stats = re.search(r"if\s*\(s\)\s*\{", tail)
    need(stats is not None, "changed completion statistics arm")
    stats_end = matching(tail, stats.end() - 1, "{", "}")
    need(compact(tail[stats_end + 1:]) == "return1;", "changed successful result path")
    return tail[:stats.start()] + tail[stats_end + 1:]


def translation_unit(source):
    cpu = stripped((ROOT / CPU).read_text(encoding="utf-8"))
    state = stripped((ROOT / STATE).read_text(encoding="utf-8"))
    arch_fields = declarations(
        record(cpu, "CPUArchState"),
        ("ip", "last_successful_bundle", "psr", "exception_state", "rse", "instruction_group_start"),
    )
    exception_fields = declarations(record(state, "IA64ExceptionState"), ("fault_slot",))
    rse_fields = declarations(record(state, "IA64RSEState"), ("rse_gr_dirty",))
    region_fields = declarations(record(source, "IA64LLVMRegion"), ("bundles", "stop", "code"))
    ri_mask = re.findall(r"(?m)^#define IA64_PSR_RI_MASK\s+[^\n]+", cpu)
    need(len(ri_mask) == 1, "missing PSR.RI field definition")
    return "\n".join([
        '#include "contrib/ia64-llvm/region.h"', *ri_mask,
        f"typedef struct IA64ExceptionState {{ {exception_fields} }} IA64ExceptionState;",
        f"typedef struct IA64RSEState {{ {rse_fields} }} IA64RSEState;",
        f"typedef struct CPUArchState {{ {arch_fields} }} CPUIA64State;",
        f"typedef struct IA64LLVMRegion {{ {region_fields} }} IA64LLVMRegion;",
        "uint32_t completed(CPUIA64State *env, IA64LLVMRegion *r,",
        "                   uint64_t pc, bool fixed, bool tb_entry) {",
        source_success(source), "}",
    ])


def lift(unit, host):
    machine = Machine(clang_ast(unit, host), Bits(input_rank))
    bits = machine.bits
    x = {key: bits.word(key, width) for key, width in INPUTS.items()}

    def fields(record_name, names):
        declaration = machine.records[f"struct {record_name}"]
        values = {}
        for key, field in names.items():
            c_type = declaration[key]
            if isinstance(field, str):
                need(machine.integer(c_type)[0] == INPUTS[field], f"changed field width {record_name}.{key}")
                values[key] = x[field]
            elif isinstance(field, tuple):
                element = c_type.removesuffix("[2]")
                need(c_type == f"{element}[2]" and
                     all(machine.integer(element)[0] == INPUTS[name] for name in field),
                     f"changed field array {record_name}.{key}")
                values[key] = Array(tuple(x[name] for name in field))
            else:
                values[key] = field
        return Record(values)

    env = fields("CPUArchState", {
        "ip": "oldIp", "last_successful_bundle": "oldBundle", "psr": "psr",
        "instruction_group_start": "groupStart",
        "exception_state": fields("IA64ExceptionState", {"fault_slot": "faultSlot"}),
        "rse": fields("IA64RSEState", {"rse_gr_dirty": ("dirtyLo", "dirtyHi")}),
    })
    region = fields("IA64LLVMRegion", {
        "bundles": "bundles", "stop": "stop",
        "code": fields("IA64LLVMCode", {"dirty": ("maskLo", "maskHi")}),
    })
    frame = Frame(1, {"env": env, "region": region})
    passed = machine.call("completed", [
        Pointer(((1, Ref("env")),)), Pointer(((1, Ref("region")),)),
        x["pc"], x["fixed"], x["tbEntry"],
    ], frame)
    need(machine.called == {"completed"} and frame.ram["region"] == region,
         "unexpected effects during normal completion")
    effects = frame.ram["env"].fields
    dirty = effects["rse"].fields["rse_gr_dirty"].elements
    observations = {
        "Ip": effects["ip"], "Bundle": effects["last_successful_bundle"], "Psr": effects["psr"],
        "Group": effects["instruction_group_start"], "FaultSlot": effects["exception_state"].fields["fault_slot"],
        "DirtyLo": dirty[0], "DirtyHi": dirty[1], "Result": passed,
    }
    return [lift_definition(bits, f"c{key}", BINDERS, value) for key, value in observations.items()]


def generate(source):
    with tempfile.TemporaryDirectory(prefix="ia64-llvm-completion-ast-") as work:
        unit = Path(work) / "completion.c"
        unit.write_text(translation_unit(source), encoding="utf-8")
        amd64, aarch64 = [lift(unit, host) for host in HOSTS]
    need(amd64 == aarch64, "LLVM completion differs on AMD64 and AArch64")
    expected = {
        "Ip": "pc + (bundles.zeroExtend 64 <<< 4#64)",
        "Bundle": "pc + ((bundles.zeroExtend 64 - 1) <<< 4#64)",
        "Psr": "if tbEntry = 1 then psr else psr &&& ~~~(3#64 <<< 41#64)",
        "Group": "stop",
        "FaultSlot": "0#32",
        "DirtyLo": "if fixed = 1 then dirtyLo else dirtyLo ||| maskLo",
        "DirtyHi": "if fixed = 1 then dirtyHi else dirtyHi ||| maskHi",
        "Result": "1#32",
    }
    proofs = [
        f"theorem complete{key} {BINDERS} : c{key} {ARGS} = ({term}) := by\n"
        f"  simp only [c{key}]\n  all_goals bv_decide"
        for key, term in expected.items()
    ]
    return "\n\n".join([
        "import Std.Tactic.BVDecide", "namespace LlvmCompletion",
        "set_option linter.unusedVariables false", "set_option maxRecDepth 8192",
        *amd64, *proofs, "end LlvmCompletion",
    ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--mutation-test", action="store_true")
    args = parser.parse_args()
    source = stripped((ROOT / RUNTIME).read_text(encoding="utf-8"))
    lean = generate(source)
    if args.emit_lean is not None:
        args.emit_lean.write_text(lean, encoding="utf-8")
        return
    result = run_lean(lean)
    need(result.returncode == 0, result.stdout + result.stderr)
    print("LLVM normal completion: IP, prior bundle, PSR.ri, group stop, fault slot, dirty bits and return passed")
    if args.mutation_test:
        old = "env->last_successful_bundle = env->ip - 16;"
        need(source.count(old) == 1, "missing prior-bundle mutation target")
        result = run_lean(generate(source.replace(old, "env->last_successful_bundle = env->ip;")))
        need(result.returncode != 0 and "counterexample" in result.stdout,
             f"Lean did not refute changed prior bundle:\n{result.stdout}{result.stderr}")
        print("LLVM normal completion: Lean refuted advancing the prior bundle too far")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from None
