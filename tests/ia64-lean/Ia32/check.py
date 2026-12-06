#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Prove source-derived IA-32 mode bridge register and field projections."""

import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from FullDecode.cast import Frame, Machine, children, ctype
from FullDecode.check import ROOT, c_function, get_match, lift_definition, run_lean, uncomment


def expression(source, left):
    return get_match(rf"{re.escape(left)}\s*=\s*([^;]+);", source, left)[1]


def macro(source, name):
    joined = source.replace("\\\n", " ")
    return get_match(rf"^#define\s+{name}\s+([^\n]+)$", joined, name)[0]


def storage_and_selectors(state_source, cpu_source, x86_source, entry, leave):
    gpr_base = "IA64_IA32_GR_INTEGER_BASE"
    gpr_members = ("EAX", "ECX", "EDX", "EBX", "ESP", "EBP", "ESI", "EDI")
    enum_names = [f"R_{name}" for name in gpr_members] + ["R_CS"]
    names = ("IA64_GR_RETURN0", gpr_base, "IA64_GR_GLOBAL_POINTER",
             "IA64_IA32_GR_RETURN_POINTER", "IA64_IA32_GR_DATA_SELECTORS",
             "IA64_IA32_GR_SYSTEM_SELECTORS")
    enums = []
    for name in (*names, *enum_names):
        src = x86_source if name in enum_names else cpu_source
        value = get_match(rf"\b{name}\s*=\s*(\w+),", src, name)[1]
        enums.append(f"{name} = {value},")
    yield f"enum BridgeRegisters {{ {' '.join(enums)} }};"
    loops = [get_match(r"for \(i = 0; i < ([0-9]+); i\+\+\) \{([^}]+)\}", text, key)
             for text, key in ((entry, "GR import loop"), (leave, "GR export loop"))]
    yield f"""
uint32_t cEntryCount(void) {{ return {loops[0][1]}; }}
uint32_t cExitCount(void) {{ return {loops[1][1]}; }}
uint32_t cGprIndex(unsigned i) {{ return {gpr_base} + i; }}
uint32_t cGprNames(void) {{
    return R_EAX << 28 | R_ECX << 24 | R_EDX << 20 | R_EBX << 16 |
           R_ESP << 12 | R_EBP << 8 | R_ESI << 4 | R_EDI;
}}
uint64_t cGprEnter(uint64_t raw) {{
    return {expression(loops[0][2], 'xenv->regs[i]').replace(f'env->gr[{gpr_base} + i]', 'raw')};
}}
uint64_t cGprLeave(uint64_t raw) {{
    return {expression(loops[1][2], f'env->gr[{gpr_base} + i]').replace('xenv->regs[i]', 'raw')};
}}
"""
    params, body = c_function(state_source, "ia32_selector")
    yield f"static uint16_t ia32_selector({params}) {{ {body} }}"
    _, load_desc = c_function(state_source, "ia32_load_desc")
    get_match(r"selector", expression(load_desc, "cache->selector"), "selector cache", full=True)
    groups = {"ds": ("segs[R_DS]", "segs[R_ES]", "segs[R_FS]", "segs[R_GS]"),
              "cs": ("segs[R_CS]", "segs[R_SS]", "ldt", "tr")}
    for group, paths in groups.items():
        selected = f"selectors_{group}"
        source = expression(entry, f"uint64_t {selected}")
        index = get_match(r"env->gr\[(\w+)\]", source, selected, full=True)[1]
        outgoing = f"{group}_selectors"
        get_match(outgoing, expression(leave, f"env->gr[{index}]"), selected, full=True)
        yield f"uint64_t c{group}SelectorIndex(void) {{ return {index}; }}"
        yield f"uint64_t c{group}Load(uint64_t raw) {{"
        for index, path in enumerate(paths):
            argument = get_match(
                rf"ia32_load_desc\(&xenv->{re.escape(path)},\s*ia32_selector\({selected},\s*([0-9]+)\),",
                entry, path,
            )[1]
            yield f"    uint64_t s{index} = ia32_selector(raw, {argument});"
        yield "    return s0 | s1 << 16 | s2 << 32 | s3 << 48;"
        yield "}"
        rhs = expression(leave, outgoing)
        for index, path in enumerate(paths):
            rhs = rhs.replace(f"xenv->{path}.selector", f"s{index}")
        yield f"""
uint64_t c{group}Store(uint32_t s0, uint32_t s1, uint32_t s2, uint32_t s3) {{
    return {rhs};
}}
"""


def addressing(state_source, jmpe_source, entry, leave):
    _, body = c_function(state_source, "ia64_ia32_virtual_ip")
    _, jmpe = c_function(jmpe_source, "helper_ia32_jmpe")
    input_ip = expression(entry, "xenv->eip")
    target_ip = expression(jmpe, "uint32_t target_ip")
    next_ip = expression(jmpe, "env->gr[IA64_IA32_GR_RETURN_POINTER]")
    get_match(r"ia64_ia32_sync_to_ia64\(env\);\s*env->gr\[IA64_IA32_GR_RETURN_POINTER\]",
              jmpe, "completed JMPE state export")
    return_route = expression(leave, "env->ip")
    get_match(r"ia64_ia32_virtual_ip\(env\)", return_route, "bridge exit IP", full=True)
    input_ip = input_ip.replace("env->ip", "raw").replace("xenv->segs[R_CS].base", "low")
    body = body.replace("env->ia32.segs[R_CS].base", "low").replace("env->ia32.eip", "raw")
    target_ip = target_ip.replace("xenv->segs[R_CS].base", "low").replace("target_eip", "raw")
    return f"""
uint64_t cIpEnter(uint64_t raw, uint64_t low) {{ return {input_ip}; }}
uint64_t cIpLeave(uint64_t raw, uint64_t low) {{ {body} }}
uint64_t cJmpeIp(uint64_t raw, uint64_t low) {{ return {target_ip}; }}
uint64_t cJmpeReturn(uint64_t next_ip) {{ return {next_ip}; }}
uint64_t cJmpeReturnIndex(void) {{ return IA64_IA32_GR_RETURN_POINTER; }}
"""


def flags(state_source, x86_source, cc_source, entry, leave):
    for name in ("CC_C", "CC_P", "CC_A", "CC_Z", "CC_S", "CC_O", "DF_MASK"):
        yield macro(x86_source, name)
    yield macro(state_source, "IA32_EFLAGS_CC_MASK")
    yield macro(state_source, "IA32_EFLAGS_VALID_MASK")
    imported = expression(entry, "uint32_t eflags").replace("env->ar_eflag", "raw")
    exported = expression(leave, "env->ar_eflag")
    plus_fixed = expression(leave, "uint32_t eflags").replace("cpu_compute_eflags(xenv)", "raw")
    _, helper = c_function(x86_source, "cpu_compute_eflags")
    helper = (helper.replace("env->eflags", "raw").replace("tcg_enabled()", "true")
              .replace("cpu_cc_compute_all(env)", "low").replace("env->df", "df")
              .replace("eflags |=", "eflags = eflags |"))
    _, cc_helper = c_function(cc_source, "helper_cc_compute_all")
    _, cc_compute = c_function(cc_source, "cpu_cc_compute_all")
    get_match(r"\s*return helper_cc_compute_all\(CC_DST, CC_SRC, CC_SRC2, CC_OP\);\s*",
              cc_compute, "flag computation route", full=True)
    get_match(r"#define CC_SRC\s+\(env->cc_src\)", macro(x86_source, "CC_SRC"),
              "arithmetic flag storage", full=True)
    get_match(r"#define CC_OP\s+\(env->cc_op\)", macro(x86_source, "CC_OP"),
              "condition-code operation storage", full=True)
    get_match(r"case CC_OP_EFLAGS:\s*return src1;", cc_helper, "eager flag transfer")
    get_match(r"xenv->cc_op\s*=\s*CC_OP_EFLAGS;", entry, "initial eager flag representation")
    yield f"""
uint32_t cFlagsEnter(uint64_t raw) {{ return {imported}; }}
uint32_t cFlagsLeave(uint32_t raw) {{
    uint32_t eflags = {plus_fixed};
    return {exported};
}}
uint32_t cFlagArithmetic(uint32_t eflags) {{ return {expression(entry, 'xenv->cc_src')}; }}
int32_t cFlagDirection(uint32_t eflags) {{ return {expression(entry, 'xenv->df')}; }}
uint32_t cFlagOrdinary(uint32_t eflags) {{ return {expression(entry, 'xenv->eflags')}; }}
uint32_t cFlagRebuild(uint32_t raw, uint32_t low, int32_t df) {{ {helper} }}
"""


def floating(root, state, x86, entry, leave):
    fp_header = uncomment((root / "target/ia64/fpreg.h").read_text(encoding="utf-8"))
    softfloat = uncomment((root / "include/fpu/softfloat-types.h").read_text(encoding="utf-8"))
    emit = uncomment((root / "target/i386/tcg/emit.c.inc").read_text(encoding="utf-8"))
    for name in ("IA64_FP_REG_SPECIAL_EXP", "IA64_FP_REG_INTEGER_EXP"):
        yield macro(fp_header, name)
    for name, result in (("ia32_ext_exp", "uint16_t"), ("ia32_reg_exp", "uint32_t")):
        params, body = c_function(state, name)
        yield f"static {result} {name}({params}) {{ {body} }}"

    _, load = c_function(state, "ia32_load_fp")
    _, store = c_function(state, "ia32_store_fp")
    get_match(r"ia32_load_fp\(env\);\s*$", entry, "bridge floating register import")
    get_match(r"ia32_store_fp\(env\);\s*$", leave, "bridge floating register export")
    for direction, body in (("In", load), ("Out", store)):
        count = get_match(r"for \(i = 0; i < ([0-9]+); i\+\+\)", body, "floating register count")[1]
        yield f"uint32_t cFpCount{direction}(void) {{ return {count}; }}"
    _, constructor = c_function(fp_header, "ia64_make_floatx80")
    get_match(r"mant", expression(constructor, "value.low"), "x87 mantissa storage", full=True)
    get_match(r"exp", expression(constructor, "value.high"), "x87 sign/exponent storage", full=True)
    ext = expression(load, "ext")
    index, packed = get_match(
        r"ia64_fpreg_to_spill\(env,\s*([^,]+),\s*&low,\s*&high\);\s*ext\s*=[^;]+;\s*"
        r"xenv->fpregs\[i\]\.d\s*=\s*ia64_make_floatx80\(([^,]+),\s*low\);",
        load, "x87 entry spill",
    ).groups()
    yield f"uint32_t cX87In(unsigned i) {{ return {index}; }}"
    yield f"uint16_t cX87HighIn(uint64_t high) {{ uint16_t ext = {ext}; return {packed}; }}"
    index = get_match(r"ia64_fpreg_from_spill\(env,\s*([^,]+),\s*xenv->fpregs\[i\]\.d\.low,\s*spill_high\);",
                      store, "x87 exit spill")[1]
    get_match(r"xenv->fpregs\[i\]\.d\.high", expression(store, "uint16_t high"),
              "x87 exit source", full=True)
    yield f"uint32_t cX87Out(unsigned i) {{ return {index}; }}"
    yield f"uint64_t cX87HighOut(uint16_t high) {{ return {expression(store, 'uint64_t spill_high')}; }}"

    top_in = expression(load, "xenv->fpstt")
    top_out = expression(store, "uint64_t fsr").replace("xenv->fpus", "status").replace("xenv->fpstt", "top")
    yield macro(state, "IA32_FPUS_TOP_MASK")
    yield f"uint32_t cFpTopIn(uint64_t fsr) {{ return {top_in}; }}"
    yield f"uint32_t cFpTopOut(uint32_t status, uint32_t top) {{ return ({top_out}) >> 11 & 7; }}"
    for lane in range(2):
        field = rf"xenv->xmm_regs\[i\]\.ZMM_Q\({lane}\)"
        index = get_match(r"ia64_fpreg_to_spill\(env,\s*([^,]+),\s*&low,\s*&high\);\s*"
                          + field + r"\s*=\s*low;", load, "XMM entry lane")[1]
        yield f"uint32_t cXmmIn{lane}(unsigned i) {{ return {index}; }}"
        index, exponent = get_match(
            r"ia64_fpreg_from_spill\(env,\s*([^,]+),\s*" + field + r",\s*([^)]+)\);",
            store, "XMM exit lane",
        ).groups()
        yield f"uint32_t cXmmOut{lane}(unsigned i) {{ return {index}; }}"
        yield f"uint32_t cXmmExponent{lane}(void) {{ return {exponent}; }}"

    # Source layout for the x87 significand and the MMX lane that aliases it.
    get_match(r"offsetof\(CPUX86State,\s*fpregs\[reg\]\.mmx\)",
              macro(emit, r"MMX_OFFSET\(reg\)"), "MMX route")
    get_match(r"_q_MMXReg\[n\]", macro(x86, r"MMX_Q\(n\)"), "MMX lane")
    yield "#include <stddef.h>"
    yield "_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, \"FP backing layout is little endian\");"
    yield get_match(r"typedef uint32_t float32;", softfloat, "float32 storage")[0]
    yield get_match(r"typedef uint64_t float64;", softfloat, "float64 storage")[0]
    yield get_match(r"typedef struct \{[^{}]+\}\s*floatx80;", softfloat, "floatx80 storage")[0]
    for name in ("MMXReg", "FPReg"):
        yield get_match(rf"typedef union(?: {name})? \{{[^{{}}]+\}}\s*{name};", x86, name)[0]
    yield """enum FpBackingOffsets {
    MmxMantissa = (int)offsetof(FPReg, mmx._q_MMXReg),
    X87Mantissa = (int)offsetof(FPReg, d.low)
};
uint32_t cMmxMantissaOffset(void) { return MmxMantissa; }
uint32_t cX87MantissaOffset(void) { return X87Mantissa; }"""


def source(root):
    state, cpu, x86, cc, jmpe = (
        uncomment((root / path).read_text(encoding="utf-8"))
        for path in ("target/ia64/ia32/state.c", "target/ia64/cpu.h", "target/i386/cpu.h",
                     "target/i386/tcg/cc_helper.c", "target/ia64/ia32/transition_helper.c")
    )
    _, entry = c_function(state, "ia64_ia32_enter")
    _, leave = c_function(state, "ia64_ia32_sync_to_ia64")
    yield "#include <stdbool.h>\n#include <stdint.h>\n#include <limits.h>"
    yield '_Static_assert(CHAR_BIT == 8 && sizeof(long) == 8, "IA-32 bridge uses the LP64 host ABI");'
    yield from storage_and_selectors(state, cpu, x86, entry, leave)
    yield addressing(state, jmpe, entry, leave)
    yield from flags(state, x86, cc, entry, leave)
    yield from floating(root, state, x86, entry, leave)


def lift(machine, name, output_width, parameters=()):
    bits = machine.bits
    args = " ".join(f"({name} : BitVec {width})" for name, width in parameters)
    result = machine.call(name, [bits.word(name, width) for name, width in parameters], Frame(1, {}))
    return lift_definition(bits, name, args, result, f"BitVec {output_width}")


def arithmetic(machine, name):
    """Lower straight-line, typed C word expressions without expanding a BDD."""
    ops = {"+": "+", "-": "-", "/": "/", "&": "&&&", "|": "|||", "^": "^^^",
           ">>": ">>>", "<<": "<<<"}

    def width(node):
        return machine.integer(ctype(node))[0]

    def term(node):
        kind = node["kind"]
        args = children(node)
        if kind == "DeclRefExpr":
            return node["referencedDecl"]["name"]
        if kind == "IntegerLiteral":
            return f"({node['value']}#{width(node)})"
        if kind in ("ImplicitCastExpr", "CStyleCastExpr"):
            if node.get("castKind") == "IntegralToBoolean":
                return f"(if ({term(args[0])}) = 0 then 0#1 else 1#1)"
            _, signed = machine.integer(ctype(args[0]))
            fn = "signExtend" if signed else "zeroExtend"
            return f"({term(args[0])}).{fn} {width(node)}"
        if kind == "ParenExpr":
            return term(args[0])
        if kind == "UnaryOperator" and node["opcode"] == "~":
            return f"(~~~({term(args[0])}))"
        if kind == "BinaryOperator" and node["opcode"] == "==":
            return f"(if ({term(args[0])}) = ({term(args[1])}) then 1#{width(node)} else 0#{width(node)})"
        if kind == "BinaryOperator" and node["opcode"] in ops:
            op = ops[node["opcode"]]
            return f"(({term(args[0])}) {op} ({term(args[1])}))"
        if kind == "CallExpr":
            ref, *argv = args
            named = children(ref)[0]["referencedDecl"]["name"]
            return f"({named} {' '.join(f'({term(arg)})' for arg in argv)})"
        raise ValueError(f"unsupported word expression in {name}: {kind}")

    *parameters, block = children(machine.functions[name])
    statements = children(block)
    args = " ".join(f"({param['name']} : BitVec {width(param)})" for param in parameters)
    out = [f"def {name} {args} : BitVec {width(children(statements[-1])[0])} :="]
    for item in statements:
        if item["kind"] == "DeclStmt":
            for decl in children(item):
                if exp := children(decl):
                    out.append(f"  let {decl['name']} : BitVec {width(decl)} := {term(exp[0])}")
        elif item["kind"] == "BinaryOperator" and item["opcode"] == "=":
            lhs, rhs = children(item)
            out.append(f"  let {term(lhs)} : BitVec {width(lhs)} := {term(rhs)}")
        elif item["kind"] == "ReturnStmt":
            out.append("  " + term(children(item)[0]))
        else:
            raise ValueError(f"unsupported word statement in {name}: {item['kind']}")
    return "\n".join(out)


def generate(root, work):
    path = work / "bridge.c"
    path.write_text("\n".join(source(root)) + "\n", encoding="utf-8")
    clang = shlex.split(os.environ.get("CLANG", "clang"))
    ast = subprocess.run([*clang, "-std=c11", "-fsyntax-only", "-Xclang", "-ast-dump=json", str(path)],
                         stdout=subprocess.PIPE, check=True, text=True)
    machine = Machine(json.loads(ast.stdout))
    unary64 = (("raw", 64),)
    unary32 = (("raw", 32),)
    selector_args = tuple((name, 32) for name in ("raw", "low", "high", "address"))
    functions = [
        ("cEntryCount", 32, ()), ("cExitCount", 32, ()), ("cGprIndex", 32, unary32),
        ("cGprNames", 32, ()), ("cGprEnter", 64, unary64), ("cGprLeave", 64, unary64),
        ("cdsSelectorIndex", 64, ()), ("ccsSelectorIndex", 64, ()),
        ("cdsLoad", 64, unary64), ("ccsLoad", 64, unary64),
        ("cdsStore", 64, selector_args), ("ccsStore", 64, selector_args),
        ("cJmpeReturn", 64, unary64), ("cJmpeReturnIndex", 64, ()),
        ("cFlagsEnter", 32, unary64), ("cFlagsLeave", 32, unary32),
        ("cFlagArithmetic", 32, unary32), ("cFlagDirection", 32, unary32),
        ("cFlagOrdinary", 32, unary32),
        ("cFlagRebuild", 32, (("raw", 32), ("low", 32), ("high", 32))),
        *((f"cFpCount{direction}", 32, ()) for direction in ("In", "Out")),
        *((f"cX87{direction}", 32, unary32) for direction in ("In", "Out")),
        *((f"cXmm{direction}{lane}", 32, unary32) for direction in ("In", "Out") for lane in range(2)),
        *((f"cXmmExponent{lane}", 32, ()) for lane in range(2)),
        ("cX87HighIn", 16, unary64), ("cX87HighOut", 64, (("raw", 16),)),
        ("cFpTopIn", 32, unary64), ("cFpTopOut", 32, (("raw", 32), ("low", 32))),
        ("cMmxMantissaOffset", 32, ()), ("cX87MantissaOffset", 32, ()),
    ]
    projections = [lift(machine, *function) for function in functions]
    projections.extend(arithmetic(machine, name) for name in ("cIpEnter", "cIpLeave", "cJmpeIp"))
    return "\n\n".join(["import Std.Tactic.BVDecide", "namespace IA64.IA32Bridge",
                        "set_option maxRecDepth 16384", "set_option maxHeartbeats 0",
                        "set_option linter.unusedVariables false",
                        *projections,
                        (HERE / "Bridge.lean.inc").read_text(), "end IA64.IA32Bridge"]) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix="ia64-ia32-bridge-") as temp:
        work = Path(temp)
        text = generate(args.source_root.resolve(), work)
        if args.emit_lean:
            args.emit_lean.write_text(text, encoding="utf-8")
        proof = work / "Bridge.lean"
        proof.write_text(text, encoding="utf-8")
        run_lean(work, proof, "-s", "32768", "-DwarningAsError=true")
    print("IA-32 bridge register, selector, IP and EFLAG projections proved.")


if __name__ == "__main__":
    main()
