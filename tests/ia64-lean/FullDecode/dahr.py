#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check published M50 and M43 decoder outcomes for CPUs without DAHR."""

import argparse
import re
import sys
from functools import reduce
from pathlib import Path
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from FullDecode.check import (FLAGS, Frame, Machine, ROOT, c_function, generate as decode_bundle, get_ast,
                   get_match, lift_definition, run_lean, selected, uncomment)
from ExceptionEntry import check as entry, completion, instruction_debug, suppression
from Integer.check import compact, require
from SlotControl import add, alu, check as slot_control, movl
from SlotControl.reify import fixed


# Intel 327132-001 §2.2.3 describes DAHR as new in the 9500 series.
# List every concrete registered canonical CPU. Aliases target these types.
PRE_9500 = (
    "merced-800", "mckinley-1000", "mckinley-900", "deerfield-1000",
    "madison-1400-1.5m", "madison-1600-3m", "madison-1400-4m", "madison-1500", "madison-1600-9m",
    "montecito-9010", "montecito-9015", "montecito-9020", "montecito-9030", "montecito-9040",
    "montecito-9050", "montvale-9150n", "montvale-9110n", "montvale-9120n", "montvale-9130m",
    "montvale-9140m", "montvale-9140n", "montvale-9150m", "montvale-9152m",
    "tukwila-9310", "tukwila-9320", "tukwila-9330", "tukwila-9340", "tukwila-9350",
)


def model_table(root):
    cpu = uncomment((root / "target/ia64/cpu.c").read_text(encoding="utf-8"))
    require("DEFINE_TYPES(ia64_cpu_type_info)" in cpu, "IA-64 CPU table registration changed")
    table = get_match(r"static const TypeInfo ia64_cpu_type_info\[\] = \{(.*?)^\};",
                      cpu, "IA-64 CPU type table").group(1)
    names = []
    for record in re.findall(r"\{([^{}]+)\}", table):
        if ".abstract=true" in compact(record):
            continue
        name = get_match(r'\.name = IA64_CPU_TYPE_NAME\("([^"]+)"\)', record, "concrete IA-64 CPU type")[1]
        names.append(name)
    require(tuple(names) == PRE_9500, "review the DAHR capability of the changed concrete CPU table")
    aliases = get_match(r"} ia64_cpu_aliases\[\] = \{(.*?)^\};",
                        cpu, "IA-64 CPU aliases").group(1)
    targets = re.findall(r'\{\s*"[^"]+",\s*"([^"]+)"\s*\}', aliases)
    require(targets and set(targets) <= set(names), "an IA-64 CPU alias selects an unreviewed model")
    require("cpu_model=ia64_cpu_aliases[i].model;" in compact(cpu),
            "IA-64 alias resolution no longer uses the reviewed targets")
    profile = ", ".join(f'"{name}"' for name in names)
    return f"""
def concreteCpuNames : Array String := #[{profile}]
abbrev ConcreteCpu := Fin concreteCpuNames.size
"""

def check_emitter(root):
    path = root / "target/ia64/translate/gen-system.c"
    code = uncomment(path.read_text(encoding="utf-8"))
    get_match(
        r"case IA64_OP_HINT_M:\s*if \(insn->hint_m_reg_increment && op->register_index != 0\) \{"
        r"[^}]+}\s*else if \(insn->imm_base_update && op->register_index != 0\) \{[^}]+}\s*break;",
        code, "M50 no-op through hint emitter"
    )
    path = root / "target/ia64/translate/translate.c"
    code = uncomment(path.read_text(encoding="utf-8"))
    for name, digest in (movl.CONTROL | alu.CLASSIFIERS).items():
        body = fixed(code, name, digest)
        require("IA64_OP_HINT_M" not in body, f"M50 hint affects {name}")
    for name, digest in {
        "ia64_gen_insn": "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d",
        "ia64_gen_dispatch": "3bc4394b720eecbf04ab698867bd569d144c6b7f4d41adce9a1d07e495e2755b",
        "ia64_gen_prepare_insn": "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703",
        "ia64_insn_required_integer_feature": "fb503583563814860d372f87a8a937ee3b6266c2b5f51884b642ca30f5fc7965",
        "ia64_insn_may_modify_native_trap_psr": "1eb9b45aa73f69e9bcb8c68603b5267efcd9956edcce6f86b96661608e4d6f84",
        "ia64_gen_predicated_integer": "53f09bc44584f64be7304ead42ece8982c0fe9a4f5413c659fcbd2fcd9d432d7",
        "ia64_gen_native_trap_psr": "028fe1ae20dd8e9d5c19edba8beb1fd64adea49c6ecd30c328f34c2e10b8332b",
        "llvm_bundle_weight": "eb0a7874e9a13f0666305ecbda7789881aab80368d26a07a9e281732e5c20d94",
    }.items():
        fixed(code, name, digest)
    llvm = uncomment((root / "contrib/ia64-llvm/insn.h").read_text(encoding="utf-8"))
    supported = fixed(llvm, "ia64_llvm_insn_supported",
                      "158d5f262d7d1e0c3f89873c5cbdfb30d3cf73f0afd42e31e8276772b25913b3")
    require("IA64_OP_HINT_M" not in supported and "default:returnfalse;" in supported,
            "M50 is now eligible for the optional LLVM region path")
    table = uncomment((root / "target/ia64/decode/opcode.inc").read_text(encoding="utf-8"))
    opcodes = compact(table)
    require("IA64_OPCODE(HINT_M,SYSTEM,false,UNKNOWN)" in opcodes, "changed M50 hint dispatch")
    require("IA64_OPCODE(ILLEGAL,NONE,false,UNKNOWN)" in opcodes, "changed M43 Illegal Operation dispatch")
    _, dispatch = c_function(code, "ia64_gen_dispatch")
    require("IA64_GENERATOR_NONE" not in dispatch and "default:returnIA64_GEN_UNHANDLED;" in compact(dispatch),
            "changed fallback for a qualified unsupported DAHR read")
    _, prepare = c_function(code, "ia64_gen_prepare_insn")
    get_match(r"if \(ia64_current_insn_cannot_execute\(ctx, insn\)\) \{\s*"
              r"\*predicate_skip = NULL;\s*return IA64_PREPARE_NULLIFIED;\s*}\s*"
              r"skip = ia64_gen_predicate_skip\(ctx, insn, qp_value\);",
              prepare, "false qualifier before a valid M43 fault")
    _, insn = c_function(code, "ia64_gen_insn")
    get_match(r"if \(insn->opcode != IA64_OP_ILLEGAL\) \{\s*g_assert_not_reached\(\);\s*}\s*"
              r"ia64_gen_raise_exception\(IA64_EXCP_ILLEGAL, insn->address, insn->raw,\s*insn->slot\);"
              r".*?ia64_gen_predicate_end\(skip\);",
              insn, "M43 Illegal Operation after qualifier")


def generate(root, work):
    check_emitter(root)
    machine = Machine(get_ast(root, work))
    bdd = machine.bits
    raw = bdd.word("raw", 41)
    address = bdd.word("address", 64)
    slot = bdd.word("slot", 8)
    result = machine.call("ia64_decode_insn",
                          [bdd.constant(machine.enums["IA64_UNIT_M"], 32),
                           bdd.cast(raw, 64), address, slot], Frame(1, {}))
    fields = result.fields

    def selector(parts):
        terms = (bdd.eq(raw[start:start + width], bdd.constant(value, width))
                 for start, width, value in parts)
        return reduce(bdd.both, terms)

    # 248699-014 §4.4.8.3 and §4.4.7.10 (DAHR member).
    m50 = selector(((37, 4, 0), (33, 3, 0), (31, 2, 0), (27, 4, 1), (26, 1, 1), (10, 2, 1)))
    m43 = selector(((37, 4, 1), (33, 3, 0), (27, 6, 0x20)))
    common = (
        machine.truth(fields["valid"]), bdd.eq(fields["qp"], bdd.cast(raw[:6], len(fields["qp"]))),
        bdd.eq(fields["address"], address), bdd.eq(fields["slot"], slot),
        bdd.eq(fields["raw"], bdd.cast(raw, 64)), bdd.neg(machine.truth(fields["placement_illegal"])),
    )
    noFlags = tuple(bdd.neg(machine.truth(fields[name])) for name in FLAGS)
    defined = bdd.eq(fields["encoding_class"],
                     bdd.constant(machine.enums["IA64_ENCODING_DEFINED"], len(fields["encoding_class"])))
    hint_noop = reduce(bdd.both, (m50, *common, selected(machine, result, "HINT_M"), defined, *noFlags))
    encoding = fields["encoding_class"]
    reserved = bdd.eq(encoding, bdd.constant(machine.enums["IA64_ENCODING_RESERVED_IF_QP"], len(encoding)))
    conditional_illegal = reduce(bdd.both, (m43, *common, selected(machine, result, "ILLEGAL"),
                                              reserved, *noFlags))
    args = "(raw : BitVec 41) (address : BitVec 64) (slot : BitVec 8)"
    decoder, _ = decode_bundle(root, work, ("ADD", "MOV_RRGR", "MOV_DBRGR_INDEXED",
        "MOV_IBRGR_INDEXED", "MOV_PKRGR_INDEXED", "MOV_PMCGR_INDEXED",
        "MOV_PMDGR_INDEXED", "MOV_CPUID_INDEXED"))
    ordinary = add.generate(root, slot_control.generate(root))
    exception_parts = (
        entry.generate(root, include_slot_spec=False),
        completion.generate(root),
        instruction_debug.generate(root),
        (entry.HERE / "InstructionDebug.lean.inc").read_text(encoding="utf-8"),
        suppression.program(root),
    )
    shared_helpers = "\n".join(re.sub(r"^import [^\n]+\n", "", part, flags=re.M)
                               for part in exception_parts)
    return "\n".join((
        ordinary, shared_helpers, decoder.replace("import Std.Tactic.BVDecide\n", ""),
        (Path(__file__).parent.parent / "SlotControl" / "Bundle.lean.inc").read_text(encoding="utf-8"),
        "namespace IA64.Dahr\nset_option linter.unusedVariables false",
        model_table(root),
        lift_definition(bdd, "cM50HintNoop", args, (hint_noop,), "BitVec 1"),
        lift_definition(bdd, "cM43ConditionalIllegal", args, (conditional_illegal,), "BitVec 1"),
        Path(__file__).with_name("Dahr.lean.inc").read_text(encoding="utf-8"),
        Path(__file__).with_name("DahrBundle.lean.inc").read_text(encoding="utf-8"),
        Path(__file__).with_name("DahrCompletion.lean.inc").read_text(encoding="utf-8"),
        "end IA64.Dahr",
    ))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix="ia64-dahr-") as temp:
        work = Path(temp)
        text = generate(args.source_root.resolve(), work)
        if args.emit_lean:
            args.emit_lean.write_text(text, encoding="utf-8")
            return
        path = work / "Dahr.lean"
        path.write_text(text, encoding="utf-8")
        run_lean(work, path, "-DwarningAsError=true")


if __name__ == "__main__":
    main()
