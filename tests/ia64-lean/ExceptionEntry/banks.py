# SPDX-License-Identifier: GPL-2.0-or-later
"""Symbolically execute the C banked GR and NaT exchange helpers."""

import argparse
from pathlib import Path
import re
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Integer.check import function, stripped
from ExceptionEntry import check, suppression
from Llvm.guard import HOSTS, ROOT, clang_ast, lift_definition, run_lean
from Llvm.Runtime.check import declarations, record
from FullDecode.bits import Bits
from FullDecode.cast import Array, Frame, Machine, Pointer, Record, Ref, need

SYSTEM = "target/ia64/arch/system.c"
RSE = "target/ia64/arch/rse.c"
CPU = "target/ia64/cpu.h"
BANK_PARAMS = "(liveNat : BitVec 64) (inactiveNat : BitVec 16)"


def extract(source, name):
    signature = re.search(rf"(?m)^(?:static )?(?:bool|void) {name}\([^{{;]*\)\s*\{{", source)
    need(signature is not None, f"changed bank helper signature {name}")
    return signature[0] + function(source, name) + "}"


def translate(system):
    cpu = stripped((ROOT / CPU).read_text(encoding="utf-8"))
    rse = stripped((ROOT / RSE).read_text(encoding="utf-8"))
    record_fields = record(cpu, "CPUArchState")
    scalars = declarations(record_fields, ("nat", "banked_gr", "banked_nat"))
    general = re.findall(r"(?m)^\s*(uint64_t gr\[IA64_GR_COUNT\];)", record_fields)
    count = re.findall(r"(?m)^#define IA64_GR_COUNT\s+(\d+)$", cpu)
    need(len(general) == 1 and len(count) == 1, "changed CPU GR record")
    return "\n".join([
        "#include <stdint.h>", "#include <stdbool.h>", f"#define IA64_GR_COUNT {count[0]}",
        f"typedef struct CPUArchState {{ {general[0]} {scalars} }} CPUIA64State;",
        extract(rse, "ia64_gr_nat_get"), extract(rse, "ia64_gr_nat_set"),
        extract(system, "ia64_swap_banked_gr"),
    ])


def lift(unit, host):
    machine = Machine(clang_ast(unit, host), Bits(lambda bit: (bit[0], -bit[1])))
    bits = machine.bits
    state = machine.records["struct CPUArchState"]
    need(state["gr"] == "uint64_t[128]" and state["banked_gr"] == "uint64_t[16]"
         and state["nat"] == "uint64_t[2]" and machine.integer(state["banked_nat"]) == (16, False),
         "changed GR bank and/or NaT representation")
    gr = Array(tuple(bits.word(f"g{reg}", 64) for reg in range(128)))
    banked = Array(tuple(bits.word(f"b{index}", 64) for index in range(16)))
    old_nat = Array((bits.word("liveNat", 64), bits.word("highNat", 64)))
    old_bank_nat = bits.word("inactiveNat", 16)
    frame = Frame(1, {"env": Record({
        "gr": gr, "banked_gr": banked, "nat": old_nat, "banked_nat": old_bank_nat,
    })})
    pointer = Pointer(((1, Ref("env")),))
    machine.call("ia64_swap_banked_gr", [pointer], frame)
    changed = frame.ram["env"].fields
    need(machine.called == {"ia64_swap_banked_gr", "ia64_gr_nat_get", "ia64_gr_nat_set"},
         "bank transition invokes an additional helper")
    act = changed["gr"].elements
    need(act[:16] == gr.elements[:16] and act[32:] == gr.elements[32:] and
         changed["nat"].elements[1] == old_nat.elements[1],
         "bank transition modified shared or stacked register state")

    def values(name, values):
        # Retain the complete source-selected read of each arbitrary initial
        # register. All input register values are independent 64-bit words.
        initial = {value: f"live {index}" for index, value in enumerate(gr.elements[16:32])}
        initial.update({value: f"inactive {index}" for index, value in enumerate(banked.elements)})
        need(all(value in initial for value in values), "banked GR source is outside the bank")
        cases = "\n".join(f"  | {index} => {initial[value]}"
                          for index, value in enumerate(values))
        return (
            f"def {name} (live inactive : Fin 16 → BitVec 64) (index : Fin 16) : BitVec 64 :=\n"
            f"  match index.val with\n{cases}\n  | _ => 0"
        )

    return [
        values("cLiveGr", act[16:32]),
        values("cInactiveGr", changed["banked_gr"].elements),
        lift_definition(bits, "cLiveNat", BANK_PARAMS, changed["nat"].elements[0]),
        lift_definition(bits, "cInactiveNat", BANK_PARAMS, changed["banked_nat"]),
    ]


def fragment(system):
    with tempfile.TemporaryDirectory(prefix="ia64-exception-bank-ast-") as temporary:
        unit = Path(temporary) / "banks.c"
        unit.write_text(translate(system), encoding="utf-8")
        amd64, aarch64 = (lift(unit, host) for host in HOSTS)
    need(amd64 == aarch64, "banked GR exchange differs between AMD64 and AArch64")
    return "\n".join(amd64)


def generate(system):
    spec = (HERE / "Banks.lean.inc").read_text(encoding="utf-8")
    entry = (HERE / "InterruptionBanks.lean.inc").read_text(encoding="utf-8")
    control = re.sub(r"^import [^\n]+\n", "", suppression.program(ROOT, system), flags=re.M)
    return "\n".join([check.generate(ROOT), "namespace IA64BankExchange",
                      "set_option linter.unusedVariables false", fragment(system), spec,
                      "end IA64BankExchange", control, entry])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--mutation-test", action="store_true")
    args = parser.parse_args()
    source = stripped((ROOT / SYSTEM).read_text(encoding="utf-8"))
    lean = generate(source)
    if args.emit_lean is not None:
        args.emit_lean.write_text(lean, encoding="utf-8")
        return
    result = run_lean(lean)
    need(result.returncode == 0, result.stdout + result.stderr)
    print("IA-64 interruption entry: bank-zero selection and sixteen GR/NaT pairs checked on AMD64 and AArch64")
    if args.mutation_test:
        old = "env->banked_nat |= (uint16_t)(1U << i);"
        need(source.count(old) == 1, "missing banked NaT mutation target")
        changed = generate(source.replace(old, "env->banked_nat &= (uint16_t)(1U << i);"))
        result = run_lean(changed)
        need(result.returncode != 0 and "counterexample" in result.stdout,
             "Lean did not refute a lost banked NaT:\n" + result.stdout + result.stderr)
        print("IA-64 bank exchange: Lean refuted losing old active-bank NaTs")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from None
