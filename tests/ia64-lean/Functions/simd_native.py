#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compose native SIMD decoder, TCG lane effects and slot retirement."""

import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Decode.check import ROOT, get_match, run_lean, uncomment
from ExceptionEntry import check as exception
from ExceptionEntry.join import source_fault_code
from Functions.simd import simd_model
from Functions.source import compact, function
from SlotControl import add, alu, bundle, check
from SlotControl.reify import fixed

GEN_SIMD = "target/ia64/translate/gen-simd.c"
TRANSLATE = "target/ia64/translate/translate.c"
OPCODES = "target/ia64/decode/opcode.inc"
OPERANDS = "target/ia64/decode/operand.h"


def source_routes(root):
    sources = {file: uncomment((root / file).read_text(encoding="utf-8"))
               for file in (GEN_SIMD, TRANSLATE, OPCODES, OPERANDS)}
    translator = sources[TRANSLATE]
    ordinal = {opcode: n for n, opcode in enumerate(
        re.findall(r"IA64_OPCODE\((\w+),", sources[OPCODES]))}
    for name, digest in alu.CLASSIFIERS.items():
        body = fixed(translator, name, digest)
        if "IA64_OP_PSAD1" in body:
            raise ValueError(f"PSAD1 is no longer an ordinary native opcode in {name}")
        for first, last in re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", body):
            if ordinal[first] <= ordinal["PSAD1"] <= ordinal[last]:
                raise ValueError(f"PSAD1 is no longer an ordinary native opcode in {name}")
    for name in ("ia64_gen_predicated_integer", "ia64_insn_fp_read_sets",
                 "ia64_insn_fp_write_sets", "ia64_insn_may_modify_native_trap_psr",
                 "ia64_insn_may_modify_psr_ic", "ia64_insn_may_set_psr_ic"):
        body = function(translator, name,
                        "bool" if "fp_" not in name else "uint32_t",
                        "DisasContext *ctx, const Ia64Instruction *insn"
                        if name == "ia64_gen_predicated_integer" else "const Ia64Instruction *insn")
        if "IA64_OP_PSAD1" in body:
            raise ValueError(f"PSAD1 has a special control effect in {name}")
    get_match(r"^IA64_OPCODE\(PSAD1, SIMD, true, SOURCES_R2_R3\)$",
              sources[OPCODES], "PSAD1 opcode metadata")
    get_match(r"typedef struct IA64SimdOperands\s*\{\s*uint8_t destination;"
              r"\s*uint8_t source1;\s*uint8_t source2;", sources[OPERANDS], "SIMD GR operand layout")
    get_match(r"IA64_OPERAND_LAYOUT_ASSERT\(IA64SimdOperands, immediate\);",
              sources[OPERANDS], "SIMD fixed operand layout")
    emitted = """
        case IA64_OP_PSAD1: {
            TCGv_i64 result;
            if (op->destination == 0) { break; }
            result = tcg_temp_new_i64();
            gen_helper_simd_psad1(result, ia64_gr_src(op->source1), ia64_gr_src(op->source2));
            tcg_gen_mov_i64(cpu_gr[op->destination], result);
            ia64_gen_gr_nat_from_2(insn, op->destination, op->source1, op->source2);
            break;
        }
        """
    route = function(sources[GEN_SIMD], "ia64_gen_simd", "IA64GenResult",
                     "DisasContext *ctx, const Ia64Instruction *insn")
    route = compact(route)
    prefix = compact("const IA64SimdOperands *op = &insn->operands.simd; switch (insn->opcode) {")
    if (compact(emitted) not in route or not route.startswith(prefix)
            or not route.endswith("returnIA64_GEN_CONTINUE;")):
        raise ValueError("unrecognized PSAD1 TCG emitter")


def generate(root):
    source_routes(root)
    scalar_spec = (HERE / "Spec.lean.inc").read_text(encoding="utf-8")
    aliases = scalar_spec.split("-- SDM", 1)[0] + "\nend FunctionSpec\n"
    packed = (HERE / "SimdSpec.lean.inc").read_text(encoding="utf-8")
    packed_proofs = (HERE / "SimdProofs.lean.inc").read_text(encoding="utf-8")
    sad_proofs = packed_proofs.split("private theorem first_matches", 1)[0]
    data = "\n".join([aliases, packed, "\nnamespace FunctionImplementation\nopen FunctionSpec",
                      simd_model(root), sad_proofs, "end FunctionImplementation"])
    common_bundle = (check.HERE / "Bundle.lean.inc").read_text(encoding="utf-8")
    projection = get_match(r"(?ms)^def wireRI .*?(?=^def chosenWireRoute)",
                           common_bundle, "common slot wire projection")[0]
    modules = [
        data,
        add.generate(root, check.generate(root)),
        bundle.lift_decoder(root, ("PSAD1",)),
        "\nnamespace IA64Add\nopen FullDecodeSpec FullDecodeImplementation\n"
        + projection + "\nend IA64Add\n",
        (HERE / "NativeSimd.lean.inc").read_text(encoding="utf-8"),
        exception.generate(root, include_slot_spec=False),
        source_fault_code(root),
        (HERE / "NativeException.lean.inc").read_text(encoding="utf-8"),
    ]
    return modules[0] + "\n" + "\n".join(
        re.sub(r"(?m)^import .*\n", "", module) for module in modules[1:]
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    parser.add_argument("--emit-lean", type=Path)
    options = parser.parse_args()
    try:
        module = generate(options.source_root)
        if options.emit_lean:
            options.emit_lean.write_text(module, encoding="utf-8")
        else:
            with tempfile.TemporaryDirectory(prefix="ia64-native-simd-") as temp:
                path = Path(temp) / "Implementation.lean"
                path.write_text(module, encoding="utf-8")
                run_lean(Path(temp), path, "-s", "32768", "-DmaxHeartbeats=0")
            print("PASS native PSAD1 retirement boundary and ordinary Illegal Operation delivery")
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"IA-64 native SIMD check failed: {error}\n")


if __name__ == "__main__":
    main()
