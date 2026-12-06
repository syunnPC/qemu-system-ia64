#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the IA-32 scalar logic opcode selection, TCG value and EFLAG export."""

import argparse
from functools import reduce
import json
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

import check as bridge
from address import modrm_address_projections, projections as address_projections
from sign_extend import projections as sign_extend_projections
from atomic import projections as atomic_projections
from bswap_extra import projections as bswap_projections
from arithmetic import flag_projections, projections as arithmetic_projections
from FullDecode.bits import Bits
from FullDecode.cast import Machine
from cflags import SOURCES as CFLAG_SOURCES, projections as cflag_projections
from completion import exception_projections, illegal_projections, pc_projections
from completion import projections as completion_projections
from fetch import page_projections, projections as fetch_projections
from flag_control import projections as flag_control_projections
from mov_immediate import projections as mov_immediate_projections
import mov_bridge_extra
from mov_register_extra import projections as mov_register_projections
import mov_memory_extra
from lea_extra import entry_fetch_projections, lifecycle_projections, projections as lea_projections
from memory import access_projections, lock_projections, segment_projections
from memory import projections as memory_projections
from operands import modrm_projections, projections as operand_projections
from native_models import model_projection, projections as native_projections


def body(sources, file, name):
    return bridge.c_function(sources[file], name)[1]


def require_same(actual, expected, subject):
    if re.sub(r"\s+", "", actual) != re.sub(r"\s+", "", expected):
        raise ValueError(f"Source projection changed for {subject}")


def check_route(sources):
    ia64 = sources["target/ia64/translate/translate.c"]
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    x86 = sources["target/i386/tcg/translate.c"]
    decode = sources["target/i386/tcg/decode-new.c.inc"]
    emit = sources["target/i386/tcg/emit.c.inc"]
    for pattern, source, name in (
        (r"ia64_ia32_translate_code\(cs, tb, max_insns, pc, host_pc\);", ia64, "IA-32 mode dispatch"),
        (r"#define x86_translate_code ia64_ia32_translate_code", adapter, "shared x86 translator alias"),
        (r'#include "target/ia64/ia32/translate-adapter.h"', x86, "IA-32 translation adapter"),
        (r'case X86_SPECIAL_HasLock:\s*case X86_SPECIAL_BitTest:\s*accept_lock = decode.op\[0\].has_ea;',
         decode, "LOCK memory destination condition"),
        (r"if \(\(s->prefix & PREFIX_LOCK\) && !accept_lock\) \{\s*goto illegal_op;", decode, "invalid LOCK"),
        (r"illegal_op:\s*gen_illegal_opcode\(s\);", decode, "invalid-opcode exit"),
        (r"op->has_ea = true;\s*op->n = -1;", decode, "distinct memory operand selector"),
        (r"gen_load\(s, &decode, 1, s->T0\);\s*gen_load\(s, &decode, 2, s->T1\);\s*"
         r"X86_GEN_SSE_EXCEPTION_BEGIN\(s, &decode\);\s*decode.e.gen\(s, &decode\);\s*"
         r"X86_GEN_SSE_EXCEPTION_END\(s, &decode\);\s*gen_writeback\(s, &decode, 0, s->T0\);\s*}"
         r"\s*if \(decode.cc_op != -1\) \{\s*if \(decode.cc_dst\) \{"
         r"\s*tcg_gen_mov_tl\(cpu_cc_dst, decode.cc_dst\);",
         decode, "load, operation, destination and lazy flag recording"),
        (r"case X86_OP_SKIP:\s*break;", bridge.c_function(emit, "gen_writeback")[1], "TEST discard"),
        (r"#define tcg_gen_and_tl tcg_gen_and_i64", sources["include/tcg/tcg-op.h"], "AND backend operation"),
        (r"#define tcg_gen_or_tl tcg_gen_or_i64", sources["include/tcg/tcg-op.h"], "OR backend operation"),
        (r"#define tcg_gen_xor_tl tcg_gen_xor_i64", sources["include/tcg/tcg-op.h"], "XOR backend operation"),
    ):
        bridge.get_match(pattern, source, name)


def decoder_cases(sources, arithmetic=False):
    decode_file = "target/i386/tcg/decode-new.c.inc"
    decode = sources[decode_file]
    root = bridge.get_match(r"static const X86OpEntry opcodes_root\[256\]\s*=\s*\{(.*?)\n\};",
                            decode, "primary opcode table")[1]
    groups = body(sources, decode_file, "decode_group1")
    group3 = body(sources, decode_file, "decode_group3")
    require_same(body(sources, decode_file, "decode_root"), "*entry = opcodes_root[*b];", "primary selection")
    for name, rule in (
        ("ENTRY2", "X86_OP_ENTRY3(op, op0, s0, 2op, s0, op1, s1, ## __VA_ARGS__)"),
        ("ENTRYrr", "X86_OP_ENTRY3(op, None, None, op0, s0, op1, s1, ## __VA_ARGS__)"),
        ("GROUP2", "X86_OP_GROUP3(op, op0, s0, 2op, s0, op1, s1, ## __VA_ARGS__)"),
    ):
        macro = bridge.macro(decode, rf"X86_OP_{name}\(op, op0, s0, op1, s1, \.\.\.\)")
        require_same(macro.split(")", 1)[1], rule, f"{name} operand expansion")
    width = body(sources, decode_file, "decode_op_size")
    for size, logic in (
        ("b", r"MO_8"), ("v", r"s->dflag"),
        ("z", r"s->dflag == MO_16 \? MO_16 : MO_32"),
    ):
        bridge.get_match(rf"case X86_SIZE_{size}:\s*\*ot = {logic};\s*return true;",
                         width, f"{size} operand width")
    bridge.get_match(r"if \(CODE32\(s\) \^ \(\(s->prefix & PREFIX_DATA\) != 0\)\) \{"
                     r"\s*s->dflag = MO_32;\s*} else \{\s*s->dflag = MO_16;", decode, "0x66 operand override")
    ext = bridge.get_match(r"int op\s*=\s*([^;]+);\s*entry->gen\s*=\s*group1_gen\[op\];",
                           groups, "Group 1 selection")[1].replace("get_modrm(s, env)", "modrm")
    bridge.get_match(r"else \{\s*entry->special = X86_SPECIAL_HasLock;", groups, "Group 1 LOCK eligibility")
    group3_index = bridge.get_match(r"int w\s*=\s*([^;]+);\s*int reg\s*=\s*([^;]+);"
                                    r"\s*\*entry\s*=\s*opcodes_grp3\[([^]]+)\];",
                                    group3, "Group 3 selection").groups()
    bridge.get_match(r"if \(op == 7\) \{\s*entry->op1 = entry->op0;\s*entry->op0 = X86_TYPE_None;\s*"
                     r"entry->s0 = X86_SIZE_None;\s*} else", groups, "CMP destination suppression")
    operations = {"ADD": 5, "SUB": 6} if arithmetic else {"AND": 1, "OR": 2, "XOR": 3}
    readonly = 7 if arithmetic else 4
    function = "cArithmeticRoute" if arithmetic else "cLogicRoute"
    source = {"E": 1, "G": 2, "0": 3, "I": 3}
    size = {"b": "0", "v": "size", "z": "size"}

    def encoded(op, lhs, lw, rhs, rw, writes, lock):
        memory_dst = "modrm >> 6 != 3" if lhs == "E" and lock else "false"
        return (f"return ((uint32_t){op}) | ((uint32_t){size[lw]} << 3) | ((uint32_t){size[rw]} << 5) | "
                f"((uint32_t){source[lhs]} << 7) | ((uint32_t){source[rhs]} << 9) | "
                f"((uint32_t){int(writes)} << 11) | ((uint32_t)(locked && !({memory_dst})) << 12);")

    result = [f"uint16_t {function}(uint8_t raw, uint8_t modrm, bool code32, bool override, bool locked) {{",
              "int size = code32 ^ override ? 2 : 1;"]
    tags = "|".join(operations)
    rows = re.findall(rf"\[(0x[\da-fA-F]+)\]\s*=\s*X86_OP_ENTRY(2|rr)\(({tags}),\s*"
                      r"([EG0]),([bv]),\s*([EGI]),([bvz])\s*(,\s*lock)?\)", root)
    for value, form, tag, lhs, lw, rhs, rw, lock in rows:
        rendered = encoded(readonly if form == "rr" else operations[tag], lhs, lw, rhs, rw, form == "2", lock)
        result.append(f"if (raw == {value}) {rendered}")
    group_tags = bridge.get_match(r"group1_gen\[8\]\s*=\s*\{([^}]+)\}", groups, "Group 1 ALU table")[1]
    group_values = re.findall(r"gen_(\w+)", group_tags)
    group_entries = re.findall(r"\[(0x[\da-fA-F]+)\]\s*=\s*X86_OP_GROUP2\(group1,\s*E,([bv]),\s*I,([bz])", root)
    for value, lw, rw in group_entries:
        result.append(f"if (raw == {value}) {{")
        for index, tag in enumerate(group_values):
            if tag in operations:
                writes = index != 7
                rendered = encoded(operations[tag] if writes else readonly, "E", lw, "I", rw, writes, writes)
                result.append(f"  if (({ext}) == {index}) {rendered}")
        result.append("  return 0; }")
    test_groups = () if arithmetic else re.findall(
        r"\[(0x[\da-fA-F]+)\]\s*=\s*X86_OP_GROUP1\(group3\b", root)
    for value in test_groups:
        w, reg, index = group3_index
        result.extend((f"if (raw == {value}) {{",
                       f"  int w = {w.replace('*b', 'raw')};",
                       f"  int reg = {reg.replace('get_modrm(s, env)', 'modrm')};"))
        slots = re.findall(r"\[(0x[\da-fA-F]+)\]\s*=\s*X86_OP_ENTRYrr\(AND,\s*E,([bv]),\s*I,([bz])\)", group3)
        for item, lw, rw in slots:
            result.append(f"  if (({index}) == {item}) " + encoded(4, "E", lw, "I", rw, False, False))
        result.append("  return 0; }")
    return "\n".join([*result, "return 0;", "}"])


def c_projections(sources):
    emit = sources["target/i386/tcg/emit.c.inc"]
    flags = sources["target/i386/tcg/cc_helper.c"]
    helper = "target/i386/tcg/helper-tcg.h"
    host = "include/qemu/host-utils.h"
    yield "#include <stdint.h>\n#include <stdbool.h>"
    for name in ("CC_P", "CC_Z", "CC_S", "CC_C", "CC_O", "CC_A"):
        yield bridge.macro(sources["target/i386/cpu.h"], name)
    parity = body(sources, host, "parity8")
    require_same(parity, "return __builtin_parity(val);", "byte parity builtin")
    yield f"int parity8(uint8_t val) {{ {parity} }}"
    yield f"uint32_t compute_pf(uint8_t x) {{ {body(sources, helper, 'compute_pf')} }}"
    require_same(bridge.c_function(emit, "prepare_update1_cc")[1],
                 "decode->cc_dst = s->T0; decode->cc_op = op;", "lazy output fields")
    for name, operation in (("AND", "&"), ("OR", "|"), ("XOR", "^")):
        op = name.lower()
        require_same(body(sources, "tcg/tcg-op.c", f"tcg_gen_{op}_i64"),
                     f"tcg_gen_op3_i64(INDEX_op_{op}, ret, arg1, arg2);", f"{name} TCG opcode")
        code = bridge.c_function(emit, "gen_" + name)[1]
        bridge.get_match(r"tcg_gen_" + name.lower() +
                                  r"_tl\(s->T0, s->T0, s->T1\);(\s*}\s*)?"
                                  r"prepare_update1_cc\(decode, s, CC_OP_LOGICB \+ ot\);",
                                  code, f"{name} value and flag route")
        if name == "XOR":
            bridge.get_match(r"decode->op\[1\].unit == X86_OP_INT &&\s*"
                             r"decode->op\[2\].unit == X86_OP_INT &&\s*"
                             r"decode->op\[1\].n == decode->op\[2\].n\)\s*\{\s*"
                             r"tcg_gen_movi_tl\(s->T0, 0\);\s*decode->cc_op = CC_OP_EFLAGS;\s*"
                             r"decode->cc_src = tcg_constant_tl\(CC_Z \| CC_P\);",
                             code, "same-register XOR")
        name_c = "c" + name.title() + "Value"
        condition = ", uint8_t same" if name == "XOR" else ""
        value = f"lhs {operation} rhs"
        if name == "XOR":
            value = f"same ? 0 : ({value})"
        yield f"uint64_t {name_c}(uint64_t lhs, uint64_t rhs{condition}) {{ return {value}; }}"
    for target, width in (("B", "b"), ("W", "w"), ("L", "l")):
        bridge.get_match(rf"case CC_OP_LOGIC{target}:\s*flags = 0;\s*goto psz_{width};", flags,
                         f"LOGIC{target} lazy flag dispatch")
    shifts = re.findall(r"psz_([bwl]):\s*(?:#if TARGET_LONG_BITS == 64\s*)?shift \+= (\d+);", flags)
    heights = [int(value) for _, value in shifts]
    if [tag for tag, _ in shifts] != ["b", "w", "l"]:
        raise ValueError("Unsupported source flag width order")
    flags_body = bridge.get_match(r"flags \+= compute_pf\(dst\);.*?return flags;", flags,
                                  "computed P/S/Z flags")[0]
    flags_body = re.sub(r"(flags|dst) (\+|<<)= ([^;]+);", r"\1 = \1 \2 (\3);",
                        flags_body.replace("(target_long)", "(int64_t)"))
    for name, arguments, initial in (
        ("cLogicFlags", "uint8_t width, uint64_t dst", "0"),
        ("cPszFlags", "uint8_t width, uint64_t dst, uint8_t carry",
         "(carry & 1) | ((carry & 2) << 3) | ((carry & 4) << 9)"),
    ):
        yield f"""uint64_t {name}({arguments}) {{
            uint32_t flags = {initial};
            int shift = width == 0 ? {sum(heights)} : width == 1 ? {sum(heights[1:])} : {heights[2]};
            {flags_body}
        }}"""
    yield decoder_cases(sources)
    yield decoder_cases(sources, arithmetic=True)
    yield from arithmetic_projections(sources, body, require_same)
    yield from flag_projections(sources, body, require_same)
    yield from operand_projections(sources, body, require_same)
    yield from modrm_projections(sources, body, require_same)
    yield from completion_projections(sources, body, require_same)
    yield from exception_projections(sources, body, require_same)
    yield from illegal_projections(sources, body, require_same)
    yield from pc_projections(sources, body)
    yield from memory_projections(sources, body, require_same)
    yield from segment_projections(sources, body)
    yield from lock_projections(sources, body)
    yield from access_projections(sources, body)
    yield from address_projections(sources, body)
    yield from modrm_address_projections(sources, body)
    yield from atomic_projections(sources, body, require_same)
    yield from fetch_projections(sources, body, require_same)
    yield from page_projections(sources, body)
    yield from flag_control_projections(sources, body, require_same)
    yield from mov_immediate_projections(sources, body, require_same)
    mov_bridge_extra.validate(sources, body, require_same)
    yield from mov_register_projections(sources)
    yield from mov_memory_extra.projections(sources, body, require_same)
    yield from bswap_projections(sources, body, require_same)
    yield from sign_extend_projections(sources, body, require_same)
    yield from lea_projections(sources, body, require_same)
    yield from lifecycle_projections(sources, body, require_same)
    yield from entry_fetch_projections(sources, body, require_same)
    yield from cflag_projections(sources, body, require_same)
    yield from native_projections(sources, body, require_same)


class LogicMachine(Machine):
    def call(self, fn, values, frame):
        if fn == "parity8":
            return (reduce(self.bits.xor, values[0]),) + (0,) * 31
        return super().call(fn, values, frame)


def generate(root, work):
    files = (
        "configs/targets/ia64-softmmu.mak", "target/i386/tcg/decode-new.h",
        "target/ia64/translate/translate.c", "target/ia64/ia32/translate-adapter.h",
        "target/i386/tcg/translate.c", "target/i386/tcg/decode-new.c.inc", "target/i386/tcg/emit.c.inc",
        "target/i386/tcg/cc_helper.c", "target/i386/tcg/helper-tcg.h", "target/i386/cpu.h",
        "target/i386/tcg/cc_helper_template.h.inc",
        "include/tcg/tcg-op.h", "include/qemu/host-utils.h", "tcg/tcg-op.c", "include/exec/memop.h",
        "tcg/tcg-op-ldst.c", "include/tcg/tcg-op-mem.h", "include/qemu/atomic.h",
        "accel/tcg/atomic_template.h", "accel/tcg/translator.c", "target/ia64/cpu.c", "target/ia64/cpu-param.h", "include/exec/target_page.h",
        "target/ia64/arch/rse.c", "target/ia64/arch/exception.c",
        "target/ia64/ia32/excp_helper.c", "target/ia64/ia32/state.c", "target/ia64/cpu.h", "target/ia64/ia32/ia32.h",
    )
    sources = {file: bridge.uncomment((root / file).read_text(encoding="utf-8")) for file in dict.fromkeys((*files, *CFLAG_SOURCES))}
    check_route(sources)
    c = work / "Logic.c"
    c.write_text("\n".join(c_projections(sources)), encoding="utf-8")
    ast = json.loads(subprocess.check_output(
        ["clang", "-std=c11", "-fsyntax-only", "-Xclang", "-ast-dump=json", str(c)], text=True
    ))
    machine = LogicMachine(ast, Bits(rank=lambda bit: (bit[0], -bit[1])))
    pair = (("lhs", 64), ("rhs", 64))
    functions = (("cAndValue", 64, pair), ("cOrValue", 64, pair),
                 ("cXorValue", 64, pair + (("same", 8),)), ("cLogicFlags", 64, (("width", 2), ("result", 64))),
                 ("cLogicRoute", 16, (("raw", 8), ("modrm", 8), ("code32", 1),
                                      ("override", 1), ("locked", 1))))
    functions += (("cArithmeticRoute", 16, functions[-1][2]),
                  ("cPszFlags", 64, (("width", 2), ("result", 64), ("carry", 3))))
    reg = (("width", 2), ("reg", 3))
    functions += (("cRegisterIndex", 8, reg), ("cRegisterRead", 64, reg + (("cell", 64),)),
                  ("cRegisterWrite", 64, reg + (("cell", 64), ("value", 64))),
                  ("cImmediate", 64, (("width", 2), ("bytes", 32))))
    functions += (("cCompleteDebug", 32, (("psr", 64), ("eflags", 32), ("breakpoints", 32))),
                  ("cCompleteEflags", 32, (("raw", 32),)),
                  ("cCompletePsr", 64, (("psr", 64), ("hflags", 32))),
                  ("cCompleteBreakpointState", 32, ()),
                  ("cExceptionIsr", 64, (("vector", 32), ("code", 32), ("ia32Exception", 1), ("trap", 1))))
    functions += (("cScalarAlignment", 32, (("psr", 64), ("flags", 32), ("cr0", 64),
                                           ("hflags", 32), ("addr", 64), ("size", 8))),)
    functions += (("cLockOutcome", 32, (("dcr", 64), ("psr", 64), ("flags", 32), ("cr0", 64),
                                      ("hflags", 32), ("linear", 64), ("size", 3), ("writeback", 1))),)
    functions += (("cMemoryPlan", 32, (("memory", 3), ("width", 2), ("locked", 1))),
                  ("cModRMOperands", 32, (("modrm", 8),)),
                  ("cIllegalIim", 64, (("bytes", 64), ("length", 4))),
                  ("cIllegalCode", 32, (("length", 5), ("data32", 1), ("address32", 1),
                                        ("prefixBits", 3), ("segment", 8))),
                  ("cAddressAddsBase", 1, (("segment", 8), ("addseg", 1))),
                  ("cAddressParts", 64, (("modrm", 8), ("sib", 8), ("displacement", 32), ("address32", 1))),
                  ("cSegmentUpper", 32, (("descriptor", 32),)))
    functions += tuple((f"cLocked{operation}", 64, (("width", 2), ("old", 64), ("operand", 64), ("_parallel", 1)))
                       for operation in ("And", "Or", "Xor"))
    functions += (
        ("cFetchAllowed", 1, (("desc", 32), ("flags", 32), ("hflags", 32), ("cr0", 64),
                              ("cr4", 64), ("within", 1), ("span", 1))),
        ("cFetchFault", 32, (("psr", 64), ("flags", 32), ("hit", 1), ("allowed", 1))),
        ("cSecondPageProbeGate", 1, tuple((name, 1) for name in
                                         ("crosses", "within", "beyond", "firstValid", "spanValid"))),
    )
    functions += (
        ("cIa32InitialCflags", 32, (("cluster", 8), ("parallel", 1), ("icount", 1))),
        ("cIa32CurrentCflags", 32, (("base", 32), ("step", 1), ("one", 1), ("log", 1))),
        ("cIa32RetryCflags", 32, (("base", 32), ("reason", 3), ("count", 16))),
        ("cIa32CanChain", 1, (("cflags", 32), ("flags", 32))),
        ("cIa32NoGotoTb", 1, (("cflags", 32),)),
        ("cIa32NoGotoPtr", 1, (("cflags", 32),)),
        ("cIa32PCRelative", 1, (("flags", 32),)),
        ("cIa32SplitBeforeFetch", 1, (("subsequent", 1), ("pageOffset", 12))),
        ("cIa32AdvanceFetch", 8, (("subsequent", 1), ("samePage", 1), ("validFetch", 1),
                                  ("boundsProbe", 1), ("lengthProbe", 1), ("length", 8))),
        ("cSignExtendForm", 16, (("raw", 8), ("wide", 1))),
        ("cSignExtendLength", 8, (("split", 1), ("wide", 1))),
        ("cSignExtendOffset", 8, (("split", 1), ("wide", 1))),
        ("cBswapForm", 8, (("primary", 8), ("opcode", 8))),
        ("cLeaTBEnd", 8, (("flags", 32), ("samePage", 1), ("opBufferFull", 1), ("exhausted", 1))),
        ("cLeaForm", 16, (("raw", 8), ("modrm", 8), ("code32", 1), ("override", 1), ("locked", 1))),
        ("cMovMemForm", 16, (("raw", 8), ("modrm", 8), ("code32", 1), ("override", 1), ("locked", 1))),
        ("cMovRegForm", 16, (("raw", 8), ("modrm", 8), ("code32", 1), ("override", 1), ("locked", 1))),
        ("cMovImmediateSize", 8, (("width", 2),)),
        ("cMovImmediateForm", 16, (("raw", 8), ("code32", 1), ("override", 1), ("locked", 1))),
        ("cFlagControlSelect", 16, (("raw", 8), ("locked", 1))),
        ("cFlagExitMask", 32, (("code32", 1),)),
        ("cPrefixStep", 32, (("byte", 8), ("bits", 8), ("segment", 8))),
        *((f"c{op}", 32, (("raw", 32),)) for op in ("CLC", "STC", "CMC")),
        ("cCLD", 32, ()), ("cSTD", 32, ()),
        ("cNative_jump", 1, (("psr", 64), ("native", 1))),
        ("cNative_rfi", 1, (("psr", 64), ("native", 1))),
    )
    lifted = [bridge.lift(machine, *function) for function in functions]
    lifted.append(bridge.lift(machine, "cFetchBreakEnabled", 1,
                             (("psr", 64), ("address", 64), ("control", 64))))
    lifted.extend(bridge.arithmetic(machine, fn)
                  for fn in ("ia32_debug_address_match", "cFetchBreakLow", "cFetchSecondPage"))
    page_machine = LogicMachine(ast, Bits(rank=lambda bit: (bit[1], bit[0])))
    lifted.append(bridge.lift(page_machine, "cFetchCrossesPage", 1, (("linear", 32), ("size", 4))))
    segment_args = (("flags", 32), ("cr0", 64), ("hflags", 32), ("descriptor", 32),
                    ("seg", 8), ("size", 8), ("access", 8))
    segment_args += tuple((name, 1) for name in (
        "withinLower", "offsetWithinUpper", "wrap", "lastWithinUpper", "lastWithinLimit", "fullLimit"
    ))
    lifted.append(bridge.lift(machine, "cSegmentVector", 32, segment_args))
    for width, suffix in ((8, "b"), (16, "w"), (32, "l")):
        lifted.extend(bridge.arithmetic(machine, f"compute_aco_{name}{suffix}")
                      for name in ("cout", "add", "sub"))
        lifted.extend(bridge.arithmetic(machine, f"c{op}Aco{width}") for op in ("Add", "Sub"))
    lifted.extend(bridge.arithmetic(machine, func) for func in (
        "cBswapFallback",
        "cCompleteIP", "cFlagNextPc", "cAddValue", "cSubValue", "cExceptionResume", "cRelativeEip", "cAbsoluteEip",
        "cAddressSum", "cLinearAddr16", "cLinearAddr32", "cUnsegmentedOffset", "cLastOffset", "cIa32SameTBPage",
    ))
    return "\n".join([bridge.generate(root, work), "namespace IA64.IA32Logic",
                      "set_option maxRecDepth 16384", "set_option maxHeartbeats 0", *lifted,
                      model_projection(sources["target/ia64/cpu.c"], body, sources),
                      "end IA64.IA32Logic",
                      *((bridge.HERE / file).read_text(encoding="utf-8")
                        for file in ("Logic.lean.inc", "Operands.lean.inc", "Completion.lean.inc", "Memory.lean.inc",
                                     "Arithmetic.lean.inc", "LogicData.lean.inc", "Address.lean.inc", "Fetch.lean.inc",
                                     "FlagControl.lean.inc", "NativeModels.lean.inc", "MovImmediate.lean.inc",
                                     "MovRegister.lean.inc", "SequentialEip.lean.inc", "Lea.lean.inc", "LeaDataIR.lean.inc",
                                     "LeaCompletion.lean.inc", "FetchLifecycle.lean.inc", "Cflags.lean.inc", "ByteSwap.lean.inc", "SignExtend.lean.inc")),
                       mov_bridge_extra.generate(root), mov_memory_extra.generate(root)])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=bridge.ROOT)
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix="ia32-logic-") as temp:
        work = Path(temp)
        text = generate(args.source_root.resolve(), work)
        proof = work / "Logic.lean"
        proof.write_text(text, encoding="utf-8")
        if args.emit_lean:
            args.emit_lean.write_text(text, encoding="utf-8")
            return
        bridge.run_lean(work, proof, "-s", "32768", "-DwarningAsError=true")


if __name__ == "__main__":
    main()
