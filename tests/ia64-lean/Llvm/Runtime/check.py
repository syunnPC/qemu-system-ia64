#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the runtime guards for LLVM floating inputs and region entry."""

import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))

from Integer.check import function, matching, stripped
from Llvm.guard import HOSTS, ROOT, clang_ast, run_lean
from FullDecode.cast import Machine, children, ctype, need

RUNTIME = "target/ia64/llvm.c"
CPU = "target/ia64/cpu.h"
STATE = "target/ia64/internals.h"
ABI = "contrib/ia64-llvm/region.h"
NAMES = ("fp_inputs_ready", "region_inputs_ready")

# Inputs to a read-only field projection of the real C records.
FIELDS = {
    "psr": 64, "natLo": 64, "natHi": 64, "frLo": 64, "frHi": 64,
    "frNatLo": 64, "frNatHi": 64, "sof": 8, "minSof": 8, "rrbGr": 8,
    "rrbPr": 8, "rrbFr": 8, "materializedRrbFr": 8, "fullAlat": 1, "flags": 8,
    "tbEntry": 1,
}
PATHS = {
    ("env", "psr"): "psr", ("env", "nat", 0): "natLo", ("env", "nat", 1): "natHi",
    ("fr_inputs", 0): "frLo", ("fr_inputs", 1): "frHi",
    ("r", "code", "fr_inputs", 0): "frLo", ("r", "code", "fr_inputs", 1): "frHi",
    ("env", "fp", "fr_nat", 0): "frNatLo", ("env", "fp", "fr_nat", 1): "frNatHi",
    ("env", "cfm_sof"): "sof", ("r", "code", "sof"): "minSof",
    ("env", "cfm_rrb_gr"): "rrbGr", ("env", "cfm_rrb_pr"): "rrbPr",
    ("env", "cfm_rrb_fr"): "rrbFr",
    ("env", "fp", "rotating_fr_materialized_rrb"): "materializedRrbFr",
    ("env", "alat_state", "alat_full"): "fullAlat", ("r", "flags"): "flags",
    ("tb_entry",): "tbEntry",
}


def record(source, name):
    start = re.search(rf"\bstruct {name}\s*\{{", source)
    need(start is not None, f"missing C record {name}")
    opening = start.end() - 1
    return source[opening + 1:matching(source, opening, "{", "}")]


def declarations(source, names):
    result = []
    for name in names:
        matches = re.findall(rf"(?m)^\s*(\w+\s+{name}(?:\[\d+\])?);", source)
        need(len(matches) == 1, f"changed C field declaration for {name}")
        result.append(matches[0] + ";")
    return "\n".join(result)


def translation_unit(source):
    cpu = stripped((ROOT / CPU).read_text(encoding="utf-8"))
    state = stripped((ROOT / STATE).read_text(encoding="utf-8"))
    cpu_fields = declarations(record(cpu, "CPUArchState"),
                              ("psr", "nat", "cfm_sof", "cfm_rrb_gr", "cfm_rrb_pr",
                               "cfm_rrb_fr", "fp", "alat_state"))
    fp_fields = declarations(record(state, "IA64FPState"),
                             ("fr_nat", "rotating_fr_materialized_rrb"))
    alat_fields = declarations(record(state, "IA64AlatState"), ("alat_full",))
    region_fields = declarations(record(source, "IA64LLVMRegion"), ("code", "flags"))
    macros = re.findall(r"(?m)^#define IA64_PSR_[^\n]*",
                        cpu.replace("\\\n", ""))
    functions = []
    for name in NAMES:
        signature = re.search(rf"(?m)^static bool {name}\([^{{;]*\)\s*\{{", source)
        need(signature is not None, f"changed runtime guard signature for {name}")
        functions.append(signature[0] + function(source, name) + "}")
    return "\n".join([
        '#include "contrib/ia64-llvm/region.h"', *macros,
        f"typedef struct IA64FPState {{ {fp_fields} }} IA64FPState;",
        f"typedef struct IA64AlatState {{ {alat_fields} }} IA64AlatState;",
        f"typedef struct CPUArchState {{ {cpu_fields} }} CPUIA64State;",
        f"typedef struct IA64LLVMRegion {{ {region_fields} }} IA64LLVMRegion;",
        *functions,
    ])


@dataclass(frozen=True)
class Term:
    text: str
    width: int
    predicate: bool = False

    def test(self):
        return self.text if self.predicate else f"({self.text} != 0)"

    def word(self):
        return f"(bif {self.text} then 1#{self.width} else 0#{self.width})" if self.predicate else self.text


class Emit:
    def __init__(self, machine):
        self.machine = machine
        self.locals = {}

    def path(self, node):
        args = children(node)
        match node["kind"]:
            case "DeclRefExpr":
                return (node["referencedDecl"]["name"],)
            case "MemberExpr":
                return (*self.path(args[0]), node["name"])
            case "ArraySubscriptExpr":
                need(args[1]["kind"] == "IntegerLiteral", "nonconstant array subscript")
                return (*self.path(args[0]), int(args[1]["value"]))
            case "ImplicitCastExpr" | "ParenExpr":
                return self.path(args[0])
        raise ValueError(f"unsupported C field path {node['kind']}")

    def term(self, node):
        kind = node["kind"]
        args = children(node)
        width, signed = self.machine.integer(ctype(node))
        if kind == "IntegerLiteral":
            return Term(f"({int(node['value'], 0)}#{width})", width)
        if kind == "ParenExpr":
            return self.term(args[0])
        if kind in {"DeclRefExpr", "MemberExpr", "ArraySubscriptExpr"}:
            if kind == "DeclRefExpr":
                decl = node["referencedDecl"]
                if decl["kind"] == "EnumConstantDecl":
                    return Term(f"({self.machine.enums[decl['name']]}#{width})", width)
                if decl["id"] in self.locals:
                    return self.locals[decl["id"]]
            path = self.path(node)
            need(path in PATHS, f"unmapped runtime guard field {path}")
            field = PATHS[path]
            need(FIELDS[field] == width, f"changed width for {path}")
            return Term("x." + field, width)
        if kind == "CallExpr":
            paths = [self.path(arg) for arg in args]
            need(paths == [("fp_inputs_ready",), ("env",), ("r", "code", "fr_inputs")],
                 f"unexpected runtime guard call {paths}")
            return Term("(cFp x)", width, predicate=True)
        if kind == "ImplicitCastExpr":
            mode = node["castKind"]
            source = self.term(args[0])
            if mode == "IntegralToBoolean":
                return Term(source.test(), width, predicate=True)
            need(mode in {"IntegralCast", "LValueToRValue", "NoOp"}, f"unmapped C cast {mode}")
            if source.predicate or source.width == width:
                return Term(source.text, width, predicate=source.predicate)
            if source.width > width:
                cast = "truncate"
            else:
                cast = "signExtend" if self.machine.integer(ctype(args[0]))[1] else "zeroExtend"
            return Term(f"({source.word()}.{cast} {width})", width)
        if kind == "UnaryOperator" and node["opcode"] == "!":
            return Term(f"(!{self.term(args[0]).test()})", width, predicate=True)
        if kind == "BinaryOperator":
            op = node["opcode"]
            left, right = (self.term(arg) for arg in args)
            if op in {"&&", "||"}:
                return Term(f"({left.test()} {op} {right.test()})", width, predicate=True)
            if op in {"==", "!=", ">="}:
                lhs, rhs = ((left.text, right.text) if left.predicate and right.predicate and op != ">="
                            else (left.word(), right.word()))
                if op == ">=":
                    operand_signed = self.machine.integer(ctype(args[0]))[1]
                    comparison = f"{rhs}.sle {lhs}" if operand_signed else f"decide ({rhs} ≤ {lhs})"
                    return Term(f"({comparison})", width, predicate=True)
                return Term(f"({lhs} {op} {rhs})", width, predicate=True)
            ops = {"&": "&&&", "|": "|||", ">>": ">>>", "<<": "<<<"}
            need(op in ops, f"unsupported runtime guard operator {op}")
            lhs = left.word()
            if op == ">>" and signed:
                return Term(f"({lhs}.sshiftRight' {right.word()})", width)
            return Term(f"({lhs} {ops[op]} {right.word()})", width)
        raise ValueError(f"unsupported runtime guard expression {kind}")

    def sequence(self, statements):
        first, *tail = statements
        args = children(first)
        match first["kind"]:
            case "ReturnStmt":
                need(not tail, "unhandled statements after return")
                return self.term(args[0]).test()
            case "DeclStmt":
                pending = []
                for decl in args:
                    rhs = self.term(children(decl)[0])
                    name = decl["name"]
                    self.locals[decl["id"]] = Term(name, rhs.width, rhs.predicate)
                    pending.append(f"let {name} := {rhs.text}; ")
                return "".join(pending) + self.sequence(tail)
            case "IfStmt":
                need(len(args) == 2, "unsupported conditional runtime guard")
                test = self.term(args[0]).test()
                need(args[1]["kind"] == "CompoundStmt", "unbraced runtime guard conditional")
                when_true = self.sequence(children(args[1]))
                return f"(bif {test} then {when_true} else {self.sequence(tail)})"
        raise ValueError(f"unsupported runtime guard statement {first['kind']}")

    def definition(self, c_name, lean_name):
        function_node = self.machine.functions[c_name]
        return f"def {lean_name} (x : RegionInput) : Bool :=\n  " + self.sequence(
            children(children(function_node)[-1]))


def lift(source, work, host):
    unit = work / "runtime.c"
    unit.write_text(translation_unit(source), encoding="utf-8")
    machine = Machine(clang_ast(unit, host))
    return [Emit(machine).definition(c_name, lean_name)
            for c_name, lean_name in zip(NAMES, ("cFp", "cRegion"), strict=True)]


def generate(source):
    with tempfile.TemporaryDirectory(prefix="ia64-llvm-runtime-ast-") as temporary:
        amd64, aarch64 = [lift(source, Path(temporary), host) for host in HOSTS]
    need(amd64 == aarch64, "LLVM runtime guards differ on AMD64 and AArch64")
    fields = "\n".join(f"  {name} : BitVec {width}" for name, width in FIELDS.items())
    return "\n".join([
        "import Std.Tactic.BVDecide",
        "namespace LlvmRuntime",
        "structure RegionInput where", fields,
        (HERE / "Spec.lean.inc").read_text(encoding="utf-8"),
        *amd64,
        "theorem fpMatches : ∀ x, cFp x = readyFp x := by",
        "  intro x",
        "  cases x",
        "  simp only [cFp, readyFp]",
        "  bv_decide",
        "theorem regionMatches : ∀ x, cRegion x = readyRegion x := by",
        "  intro x",
        "  cases x",
        "  simp only [cRegion, fpMatches, readyRegion, readyFp]",
        "  bv_decide",
        "end LlvmRuntime",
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
    print("LLVM runtime: floating and region input readiness passed on AMD64 and AArch64")
    if args.mutation_test:
        mutations = {
            "skip floating NaT check": ("!(fr_inputs[0] & env->fp.fr_nat[0])", "true"),
            "ignore predicate rotation": ("!env->cfm_rrb_pr", "true"),
            "skip PSR mode check": ("(env->psr & psr) != IA64_PSR_IC", "false"),
        }
        for description, (old, new) in mutations.items():
            need(source.count(old) == 1, f"missing LLVM runtime mutation target: {description}")
            result = run_lean(generate(source.replace(old, new)))
            need(result.returncode != 0 and "counterexample" in result.stdout,
                 f"Lean did not refute {description}:\n{result.stdout}{result.stderr}")
            print(f"LLVM runtime: Lean refuted mutation to {description}")


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        raise SystemExit(str(error)) from None
