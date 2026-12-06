# SPDX-License-Identifier: GPL-2.0-or-later
"""Join binary packed data routes with common native TCG slot control."""

from hashlib import sha256
import re

from Decode.check import get_match
from Integer.check import cases, compact, require, switches
from generic_requests import (
    COMPARE_OPCODES as GENERIC_COMPARE_OPCODES,
    OPCODES as GENERIC_REQUEST_OPCODES,
    SHIFT_OPCODES as OUTLINED_SHIFT_OPCODES,
)
from SlotControl import alu, check
from SlotControl.reify import fixed, function

from pack import DISPATCH_DIGEST as PACK_DISPATCH, FORMS as PACKS, generate as generate_pack
from pmpy import DISPATCH_DIGEST as PMPY_DISPATCH, FORMS as MULTIPLIES, generate as generate_pmpy


AVERAGES = {
    "PAVG1": (".a9 0 2 2 3", 8, "none"),
    "PAVG2": (".a9 1 2 2 3", 16, "none"),
    "PAVGSUB1": (".a9 0 3 2 2", 8, "bytes"),
    "PAVGSUB2": (".a9 1 3 2 2", 16, "halfwords"),
}

PAIR_FORMS = {"PSAD1": ".iMajorSeven .i2 0 2 3 (some 2)"}

# Intel SDM Volume 3 MIX and UNPACK definitions, I2 encoding.
PERMUTATIONS = {
    f"{operation}{size}_{suffix}":
        f".iMajorSeven .i2 {width} 2 {extension} (some {selector})"
    for size, width in ((1, 0), (2, 1), (4, 2))
    for operation, suffix, selector, extension in (
        ("MIX", "R", 2, 0), ("MIX", "L", 2, 2),
        ("UNPACK", "H", 1, 0), ("UNPACK", "L", 1, 2),
    )
}


def check_routes(root, opcodes, *, outlined=()):
    translator = check.load(root, "target/ia64/translate/translate.c")
    emitter = check.load(root, "target/ia64/translate/gen-simd.c")
    body = function(emitter, "ia64_gen_simd")
    dispatch, = switches(body)
    routes = cases(dispatch[2])
    prefix = compact("const IA64SimdOperands *op = &insn->operands.simd; switch (insn->opcode) {")
    require(compact(body).startswith(prefix) and compact(body).endswith("returnIA64_GEN_CONTINUE;"),
            "Changed SIMD emitter dispatch or completion")
    writeback = compact("""
        tcg_gen_mov_i64(cpu_gr[op->destination], result);
        ia64_gen_gr_nat_from_2(insn, op->destination, op->source1, op->source2);
        break;
    }""")
    binary_groups = {
        "PACK": PACK_DISPATCH,
        "PMPY": PMPY_DISPATCH,
        "MIX": "40e649311c349c28c1198092c022bf6ececd34a01cf775557629a2451b4f3592",
        "UNPACK": "35cf3c78c5a2ed5e540403853fb6902b8b34b77be4817f78a8b841902c3d2dfd",
    }
    for opcode in opcodes:
        route = compact(routes[opcode])
        if opcode not in outlined:
            require(route.endswith(writeback), f"Changed {opcode} GR and NaT writes")
        for family, digest in binary_groups.items():
            if opcode.startswith(family):
                require(sha256(route.encode()).hexdigest() == digest,
                        f"Changed {family} emitter group; review slot effects")
    opcode_source = check.load(root, "target/ia64/decode/opcode.inc")
    operand_source = check.load(root, "target/ia64/decode/operand.h")
    names = re.findall(r"IA64_OPCODE\((\w+),", opcode_source)
    for opcode in opcodes:
        nat = "UNKNOWN" if opcode in outlined else "SOURCES_R2_R3"
        get_match(rf"^IA64_OPCODE\({opcode}, SIMD, true, {nat}\)$",
                  opcode_source, f"{opcode} dispatch and NaT metadata")
    get_match(r"typedef struct IA64SimdOperands\s*\{\s*uint8_t destination;\s*"
              r"uint8_t source1;\s*uint8_t source2;", operand_source, "SIMD operand overlay")
    get_match(r"IA64_OPERAND_LAYOUT_ASSERT\(IA64SimdOperands, immediate\);",
              operand_source, "SIMD immediate overlay")
    for name, digest in alu.CLASSIFIERS.items():
        body = fixed(translator, name, digest)
        for opcode in opcodes:
            require(not re.search(rf"\bIA64_OP_{opcode}\b", body),
                    f"{opcode} changed native control classification in {name}")
            for limit1, limit2 in re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", body):
                require(not names.index(limit1) <= names.index(opcode) <= names.index(limit2),
                        f"{opcode} no longer has ordinary native control in {name}")
    for name in ("ia64_insn_may_modify_native_trap_psr", "ia64_insn_may_modify_psr_ic",
                 "ia64_insn_may_set_psr_ic", "ia64_gen_predicated_integer",
                 "ia64_insn_fp_read_sets", "ia64_insn_fp_write_sets"):
        body = compact(function(translator, name))
        require(not any(f"IA64_OP_{opcode}" in body for opcode in opcodes),
                f"Changed packed instruction effect in {name}")
    require("caseIA64_GENERATOR_SIMD:returnia64_gen_simd(ctx,insn);" in compact(translator),
            "Missing native SIMD dispatch")


def media_definitions():
    encodings = {name: desc[0] for name, desc in (AVERAGES | PACKS).items()} | PERMUTATIONS | MULTIPLIES | PAIR_FORMS
    names = list(encodings)
    term = lambda key: "." + key.lower()
    lines = ["inductive MediaForm where", "  | " + " | ".join(name.lower() for name in names),
             "def mediaEncodingForm : MediaForm → FullDecodeSpec.Form"]
    lines += [f"  | {term(name)} => {encodings[name]}" for name in names]
    lines += ["def mediaWire : MediaForm → BitVec 64 → BitVec 64 → BitVec 64 → BitVec 2 →"
              " FullDecodeSpec.Observation"]
    lines += [f"  | {term(name)} => FullDecodeImplementation.bundle{name}" for name in names]
    lines += ["""
theorem mediaWireContract (form : MediaForm) :
    FullDecodeSpec.BundleContract FullDecodeImplementation.reservedUnit
      FullDecodeImplementation.mUnit FullDecodeImplementation.iUnit FullDecodeImplementation.bUnit
      FullDecodeImplementation.fUnit FullDecodeImplementation.lUnit FullDecodeImplementation.xUnit
      (mediaEncodingForm form) (mediaWire form) := by
  cases form"""]
    lines += [f"  · exact FullDecodeImplementation.{name}_complete" for name in names]
    lines += ["def mediaUsesImmediate : MediaForm → Bool",
              "  | .pavg1 | .pavg2 | .pmpysh2 | .pmpysh2_u => true", "  | _ => false"]
    lines += ["""
def mediaImmediateValid (form : MediaForm) (imm : BitVec 64) : Prop :=
  match form with
  | .pmpysh2 | .pmpysh2_u => PmpyShiftCount imm
  | _ => True
"""]
    for model in ("Tcg", "Sdm"):
        lines += [f"def media{model}Value (form : MediaForm) (a b imm : BitVec 64) : BitVec 64 :=",
                  "  match form with"]
        for name, (_, width, subtraction) in AVERAGES.items():
            if subtraction != "none":
                algorithm = "tcgAverageSub" if model == "Tcg" else "sdmAverageSub"
                value = f"{algorithm} .{subtraction} a b"
            else:
                prefix = model.lower()
                value = f"if imm = 0 then {prefix}_average_{width} a b 0 else {prefix}_averageRaz_{width} a b 0"
            lines += [f"  | {term(name)} => {value}"]
        lines += [f"  | {term(name)} => {model.lower()}_{name.lower()} a b" for name in PERMUTATIONS | PACKS]
        lines += [f"  | .pmpy2_l => {model.lower()}Pmpy2 false a b",
                  f"  | .pmpy2_r => {model.lower()}Pmpy2 true a b",
                  f"  | .pmpysh2 => {model.lower()}PmpyShift true a b imm",
                  f"  | .pmpysh2_u => {model.lower()}PmpyShift false a b imm"]
        sad = "FunctionImplementation.cSad1" if model == "Tcg" else "FunctionSpec.sad1"
        lines += [f"  | .psad1 => {sad} a b"]
    lines += ["""
set_option maxHeartbeats 1000000 in
theorem mediaValue_matches (form : MediaForm) (a b imm : BitVec 64)
    (valid : mediaImmediateValid form imm) :
    mediaTcgValue form a b imm = mediaSdmValue form a b imm := by
  cases form
  case psad1 => exact FunctionImplementation.sad1_matches a b
  case pmpysh2 => exact pmpyShift_matches true a b imm valid
  case pmpysh2_u => exact pmpyShift_matches false a b imm valid
  all_goals simp only [mediaTcgValue, mediaSdmValue, averageSub_matches,
    average_8, average_16, averageRaz_8, averageRaz_16, pmpy2_matches,
    """ + ", ".join(name.lower() for name in PERMUTATIONS | PACKS) + "]\n"]
    return "\n".join(lines)


def generate(root):
    opcodes = tuple(AVERAGES | PERMUTATIONS | PACKS | MULTIPLIES | PAIR_FORMS)
    requests = (*GENERIC_REQUEST_OPCODES, *GENERIC_COMPARE_OPCODES)
    check_routes(root, (*opcodes, "PADD4", "PSUB4", *requests), outlined=OUTLINED_SHIFT_OPCODES)
    integer = (root / "tests/ia64-lean/Integer/Spec.lean").read_text(encoding="utf-8")
    base = alu.generate(root, additional_decoders=(*opcodes, "MUX1", "MUX2", "PADD4", "PSUB4", *requests))
    require(base.startswith(integer), "Unexpected native slot proof prefix")
    return "\n".join((
        "namespace IA64Simd\n" + generate_pack(root) + generate_pmpy(root) + "\nend IA64Simd",
        base[len(integer):],
        "namespace IA64Simd\n" + media_definitions() + "\nend IA64Simd",
        (root / "tests/ia64-lean/Simd/Bundle.lean.inc").read_text(encoding="utf-8"),
    ))
