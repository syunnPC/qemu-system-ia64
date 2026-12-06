#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compose the native A1–A5 integer bundle decoders and TCG slot effects."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from FullDecode.forms import ALU
from Integer import check as integer
from SlotControl import add, bundle, check, generic_tail
from SlotControl.reify import fixed
from SlotControl.alu_emission import (
    generate_dirty_emission,
    generate_frame_emission,
    generate_gate_emission,
    generate_nat_dispatch,
    generate_value_emission,
)
from SlotControl.alu_bitcount import check_semantics as check_bitcount_semantics
from SlotControl.alu_bitfield import BITFIELDS, generate_bitfield
from SlotControl.alu_clz import generate_clz
from SlotControl.alu_extension import EXTENSIONS, generate_extension
from SlotControl.alu_fast_nat import generate_fast_nat_trace
from SlotControl.alu_generic_value import generate_wrappers
from SlotControl.alu_multiply_word import MULTIPLY_WORD, generate_multiply_word
from SlotControl.alu_nat_trace import generate_nat_trace
from SlotControl.alu_popcount import generate_popcount
from SlotControl.alu_register_shift import REGISTER_SHIFTS, generate_register_shift
from SlotControl.alu_slot_program import generate_slot_program
from Tcg import check as scalar


# These active native opcode classifiers justify the normalized zero flags
# for the selected integer formats and keep FP, privilege and atomics
# checks out of this projected preparation path.
CLASSIFIERS = {
    "ia64_insn_must_start_group": "e6a9778cf2790e83a486dbc1b9f58121e1bd2fc7b4be80cd4a785b74b5ce1722",
    "ia64_insn_must_end_group": "2c42f939cf9a45b413f750acbf9317b2db59c706e7acb837bba590f65463c52b",
    "ia64_insn_requires_slot2": "09698a1915bb7dd5e63fa04569edf89310894e6c8a599ed65c95e9f6dad04976",
    "ia64_insn_has_invalid_fp_target": "45c0306fd45d9f1874843c03e6a961af33c53e352d6c2f8597629a03bdd51be8",
    "ia64_insn_has_illegal_register": "4efa09e06e7b784d8284540fc5dd9e18bfb7d05e31ae289f3d8cd7e220223449",
    "ia64_insn_has_reserved_ar": "77ae67d6e442b84ec6c568dd09fb882ac68faaf282276f4a167b66b3bbdeb5b6",
    "ia64_insn_has_reserved_mask_field": "f5ac762856557dedc8a216db747d9e76ba97e2fe68e499374af09731c1cb297e",
    "ia64_insn_psr_ic_must_be_clear": "79b33c238d4dc58bd8111efe4323a95a1aaf7383249625833c1dc9017a01309d",
    "ia64_insn_is_privileged": "38dc979633c187b6b6410a89988bb76e18ee51bdafecfb983a6c27ee901a39cd",
    "ia64_insn_needs_16byte_atomics": "423c5dd7cd14046830cd6858252cb66d54b97f64f4da4d1e7762a99af9277303",
    "ia64_gen_check_fp_pair_bank": "a232a426f3fac170472735b1a4b57e81015ce778234b4ea6ff124955d27ec9dd",
}


def require_classification(translator, opcode_table, selected=ALU):
    ordinal = {opcode: n for n, opcode in
               enumerate(re.findall(r"IA64_OPCODE\((\w+),", opcode_table))}
    for name, digest in CLASSIFIERS.items():
        body = fixed(translator, name, digest)
        direct = set(re.findall(r"IA64_OP_(\w+)", body))
        integer.require(not direct.intersection(selected), f"Scalar classification changed in {name}")
        for start, end in re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", body):
            integer.require(not any(ordinal[start] <= ordinal[opcode] <= ordinal[end] for opcode in selected),
                            f"integer ALU tag falls inside the {name} opcode range")


def dispatch(root, additional=()):
    translator = scalar.source(root, "translate/translate.c")
    require_classification(translator, scalar.source(root, "decode/opcode.inc"), (*ALU, *additional))
    _, _, fast, _ = integer.fast_sections(translator)
    integer.require(ALU.keys() <= scalar.OPCODES.keys() and fast <= ALU.keys(),
                    "the A1–A5 decoder and scalar IR coverage disagree")
    constructors = "\n".join(f"  | {name}" for name in ALU)

    def alternatives(expression, names=ALU):
        return "\n".join(f"  | .{name} => {expression(name)}" for name in names)

    def cases(theorem):
        return "\n".join(f"  | {name} => exact {theorem(name)}" for name in ALU)

    formats = alternatives(ALU.__getitem__)
    decode = alternatives(lambda name: f"bundle{name}")
    spec = alternatives(lambda name: f"IA64Tcg.alu_{name}")
    bodies = alternatives(lambda name: f"IA64Tcg.sourceBody_{name} s i facts")
    selected = alternatives(lambda name: f"some (IA64Tcg.sourceFastStep_{name} s i facts)",
                            sorted(fast))
    branchless = alternatives(lambda name: str(name in fast).lower())
    decode_proofs = cases(lambda name: f"{name}_complete")
    source_proofs = cases(lambda name: f"IA64Tcg.sourceBody_{name}_eq s i facts sound")
    fast_proofs = cases(lambda name: f"congrArg some (IA64Tcg.fastStep_{name} s i facts sound gate)"
                        if name in fast else "rfl")
    return f"""
namespace IA64Alu
open FullDecodeSpec FullDecodeImplementation

inductive Opcode where
{constructors}

def format : Opcode → Form
{formats}

def decode : Opcode → Word → Word → Word → BitVec 2 → Observation
{decode}

def operation : Opcode → IA64Tcg.Alu
{spec}

def conditionalFast : Opcode → Bool
{branchless}

def ordinaryBody (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts) :
    Opcode → IA64Tcg.State α
{bodies}

def fastStep (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts) :
    Opcode → Option (IA64Tcg.Outcome α)
{selected}
  | _ => none

theorem decodeComplete (tag : Opcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format tag) (decode tag) := by
  cases tag with
{decode_proofs}

theorem ordinaryBody_eq (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts)
    (tag : Opcode) (sound : IA64Tcg.Sound s i facts) :
    ordinaryBody s i facts tag = IA64Tcg.SDM.operate s i (operation tag) := by
  cases tag with
{source_proofs}

theorem fastStep_eq (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (facts : IA64Tcg.Facts)
    (tag : Opcode) (sound : IA64Tcg.Sound s i facts) (gate : IA64Tcg.FastApplicability i facts) :
    fastStep s i facts tag =
      if conditionalFast tag then some (IA64Tcg.sdStep s i (operation tag)) else none := by
  cases tag with
{fast_proofs}

end IA64Alu
"""


def generate(root, additional_decoders=(), *, floating_decoders=(), extra_effects=()):
    return "\n\n".join([
        add.generate(root, check.generate(root), opcodes=(*ALU, *extra_effects)),
        bundle.lift_decoder(root, (*ALU, *additional_decoders, *floating_decoders)),
        (HERE / "Bundle.lean.inc").read_text(encoding="utf-8"),
        dispatch(root, additional_decoders),
        (HERE / "AluValueSpec.lean.inc").read_text(encoding="utf-8"),
        generate_value_emission(root),
        generate_frame_emission(root),
        generate_gate_emission(root),
        (HERE / "Alu.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluControlShape.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluDirty.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluNatDispatch.lean.inc").read_text(encoding="utf-8"),
        generate_dirty_emission(root),
        generate_nat_dispatch(root),
        (HERE / "AluDirtyProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluGenericValue.lean.inc").read_text(encoding="utf-8"),
        generate_wrappers(root),
        (HERE / "AluGenericValueProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluNatTrace.lean.inc").read_text(encoding="utf-8"),
        generate_nat_trace(root),
        (HERE / "AluNatTraceProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluFastNat.lean.inc").read_text(encoding="utf-8"),
        generate_fast_nat_trace(root),
        (HERE / "AluFastNatProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluNatIr.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluValueProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluSlotProgram.lean.inc").read_text(encoding="utf-8"),
        generate_slot_program(root),
        (HERE / "AluSlotProgramProof.lean.inc").read_text(encoding="utf-8"),
    ])


def generate_published(root, extra_decoders=(), *, floating_decoders=(), extra_helpers=(), extra_effects=()):
    bindings = "\n".join([
        *(f"def publish_{tag} := publishedOpcode .{tag}" for tag in ALU),
        *(f"def publish_{tag} := publishedExtension .{tag}" for tag in EXTENSIONS),
        *(f"def publish_{tag} := publishedRegisterShift .{tag}" for tag in REGISTER_SHIFTS),
        *(f"def publish_{tag} := publishedBitfield .{tag}" for tag in BITFIELDS),
        *(f"def publish_{tag} := publishedMultiplyWord .{tag}" for tag in MULTIPLY_WORD),
    ])
    return "\n\n".join([
        generate(root, additional_decoders=(
            *EXTENSIONS, *REGISTER_SHIFTS, *BITFIELDS, "POPCNT", "CLZ", *MULTIPLY_WORD, *extra_decoders),
            floating_decoders=floating_decoders, extra_effects=extra_effects),
        generic_tail.generate(root, extra_helpers=extra_helpers),
        (HERE / "GenericBookkeeping.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluSlotPublication.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluExtension.lean.inc").read_text(encoding="utf-8"),
        generate_extension(root),
        (HERE / "AluExtensionProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluRegisterShift.lean.inc").read_text(encoding="utf-8"),
        generate_register_shift(root),
        (HERE / "AluRegisterShiftProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluBitfield.lean.inc").read_text(encoding="utf-8"),
        generate_bitfield(root),
        (HERE / "AluBitfieldProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluPopcount.lean.inc").read_text(encoding="utf-8"),
        generate_popcount(root),
        (HERE / "AluPopcountProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluFeatureGate.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluClz.lean.inc").read_text(encoding="utf-8"),
        generate_clz(root),
        (HERE / "AluClzProof.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AluMultiplyWord.lean.inc").read_text(encoding="utf-8"),
        generate_multiply_word(root),
        (HERE / "AluMultiplyWordProof.lean.inc").read_text(encoding="utf-8"),
        "namespace IA64Alu\n" + bindings + "\nend IA64Alu",
    ])


def shortened_immediate(root, work):
    relative = Path("decode/decode.c")
    source = root / "target/ia64"
    overlay = work / "target/ia64"
    overlay.mkdir(parents=True)
    for common in ("accel", "include", "tcg"):
        (work / common).symlink_to((root / common).resolve(), target_is_directory=True)
    for part in relative.parts:
        for entry in source.iterdir():
            if entry.name != part:
                (overlay / entry.name).symlink_to(entry.resolve(), target_is_directory=entry.is_dir())
        source /= part
        overlay /= part
        if source.is_dir():
            overlay.mkdir()
    text = source.read_text(encoding="utf-8")
    mutant, count = re.subn(r"(ia64_bits\(raw, 36, 1\) << 13\),\s*)14\);",
                            r"\g<1>13);", text)
    integer.require(count == 1, "missing A4 sign-extension mutation anchor")
    overlay.write_text(mutant, encoding="utf-8")
    return work


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--coverage", action="store_true")
    parser.add_argument("--mutation-test", action="store_true")
    args = parser.parse_args()
    opcodes = (*ALU, *EXTENSIONS, *REGISTER_SHIFTS, *BITFIELDS, "POPCNT", "CLZ", *MULTIPLY_WORD)
    if args.coverage:
        print(json.dumps({f"tcg:{name}": "Native scalar bundle through published per-slot generic TCG operations"
                          for name in opcodes}, sort_keys=True))
        return
    check_bitcount_semantics(args.source_root)
    native_effects = ("AluEffects.lean.inc", "AluIssueEffects.lean.inc", "I29Effects.lean.inc", "AluValueSemantics.lean.inc",
                      "AluPackedEffects.lean.inc", "AluSlotEffects.lean.inc",
                      "BooleanEffects.lean.inc", "ArithmeticEffects.lean.inc",
                      "PointerEffects.lean.inc",
                      "NormalSlotEffects.lean.inc", "ShiftEffects.lean.inc",
                      "BitCountEffects.lean.inc", "MultiplyEffects.lean.inc")
    program = "\n\n".join([generate_published(args.source_root), *(
        (HERE / name).read_text(encoding="utf-8") for name in native_effects
    )])
    if args.emit_lean:
        args.emit_lean.write_text(program, encoding="utf-8")
        return
    result = check.lean(program)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    print(f"Slot control: {len(opcodes)} scalar opcodes refine from assigned bundles "
          "through published per-slot generic TCG operations")
    if args.mutation_test:
        with tempfile.TemporaryDirectory(prefix="ia64-alu-decoder-mutation-") as temp:
            mutant = generate(shortened_immediate(args.source_root, Path(temp)))
        result = check.lean(mutant)
        if result.returncode != 1 or "counterexample" not in result.stdout.lower():
            raise SystemExit("The altered A4 immediate was not rejected in Lean.\n"
                             + result.stdout + result.stderr)
        print("Slot control: Lean rejected shortening A4's signed immediate")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
