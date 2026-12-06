# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift FP-specific typed call recipes and touched register sets."""

import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Integer import check as c
from SlotControl import alu, check
from SlotControl.reify import recognize

BINARY = ("FADD", "FSUB", "FMPY", "FNORM", "FMIN", "FMAX", "FAMIN", "FAMAX",
          "FPMIN", "FPMAX", "FPAMIN", "FPAMAX")
TERNARY = {"FMA": "fma4", "FMS": "fms", "FNMA": "fnma4",
           "FPMA": "fpma", "FPMS": "fpma", "FPNMA": "fpma"}
CONVERT = ("FCVT_XF", "FCVT_FX", "FCVT_FXU")
PAIR = ("FCMP", "FCLASS")
APPROX = ("FRCPA", "FPRCPA", "FRSQRTA", "FPRSQRTA")
OPCODES = (*BINARY, *TERNARY, *CONVERT, "FSELECT", "FPACK", "FPCMP", "FPCVT", *PAIR, *APPROX)
FIELD = {"destination": ".destination", "source1": ".first", "source2": ".second",
         "auxiliary1": ".third", "auxiliary2": ".secondPredicate"}


@dataclass(frozen=True)
class Recipe:
    helper: str
    args: tuple[str, ...]
    reads: tuple[str, ...]
    writes: tuple[str, ...]
    fixed_destination: bool = True
    predicate_pair: bool = False


def split_arguments(source):
    """Split one normalized call, tracking nested macro arguments."""
    fields = []
    level = 0
    start = 0
    for index, char in enumerate(source):
        if char == "(":
            level += 1
        elif char == ")":
            level -= 1
            c.require(level >= 0, "Unbalanced helper call")
        elif char == "," and level == 0:
            fields.append(source[start:index])
            start = index + 1
    c.require(level == 0, "Unbalanced helper call")
    return (*fields, source[start:])


def parse_argument(source, opcode):
    if source == "ia64_fp_context(insn)":
        return ".status"
    match = re.fullmatch(r"tcg_constant_i32\((.*)\)", source)
    c.require(match is not None, f"Unknown FP helper operand {source}")
    arg = match[1]
    if arg.isdecimal():
        return f".literal {arg}"
    if arg.startswith("op->") and arg[4:] in FIELD:
        return FIELD[arg[4:]]
    if arg == "(op->immediate>>1)&1":
        return ".truncate"
    if arg == "op->immediate&1":
        return ".unsignedMode"
    if arg == "op->immediate":
        return ".immediate"
    tag = re.fullmatch(r"insn->opcode==IA64_OP_(\w+)", arg)
    c.require(tag is not None, f"Unknown FP helper operand {source}")
    return f".literal {int(tag[1] == opcode)}"


def register_access(text, name, op):
    source = c.function(text, name)
    branches = c.cases(c.switches(source)[0][2])
    if op not in branches:
        c.require(c.compact(source).endswith("default:return0;}"), f"Changed FP bank default at {name}")
        return ()
    body = c.compact(branches[op])
    if body == "return0;":
        return ()
    matches = tuple(re.findall(r"ia64_fp_reg_set\(insn->operands.common.(\w+)\)", body))
    c.require(all(field in FIELD for field in matches), f"Unknown bank operand for {op}")
    field_call = r"ia64_fp_reg_set\(insn->operands\.common\.\w+\)"
    shape = rf"(return{field_call}(?:\|{field_call})*;|sets={field_call};(?:sets\|={field_call};)+returnsets;)"
    c.require(re.fullmatch(shape, body) is not None, f"Changed FP bank access for {op}")
    return tuple(FIELD[field] for field in matches)


def source_recipes(root):
    fp = check.load(root, "target/ia64/translate/gen-fp.c")
    recognize(fp, "ia64_fp_context", """
        const IA64FloatingOperands *op = &insn->operands.floating;
        return tcg_constant_i32(IA64_FP_CONTEXT(op->status_field, op->precision));
    """)
    header = c.compact(check.load(root, "target/ia64/cpu.h")).replace("\\", "")
    c.require("#defineIA64_FP_CONTEXT_SF_MASK0x3u#defineIA64_FP_CONTEXT_PREC_SHIFT2"
              "#defineIA64_FP_CONTEXT(sf,precision)(((sf)&IA64_FP_CONTEXT_SF_MASK)|"
              "((precision)<<IA64_FP_CONTEXT_PREC_SHIFT))" in header,
              "Changed FP context encoding")
    source = check.load(root, "target/ia64/translate/translate.c")
    emitter = c.function(fp, "ia64_gen_fp")
    start, end, switch = c.switches(emitter)[0]
    c.require(c.compact(emitter[:start]) ==
              "constIA64FloatingOperands*op=&insn->operands.floating;switch(insn->opcode)"
              and c.compact(emitter[end+1:]) == "returnIA64_GEN_CONTINUE;",
              "Changed helper dispatch or completion wrapper")
    cases = c.cases(switch)
    table = check.load(root, "target/ia64/decode/opcode.inc")
    ordinal = {tag: i for i, tag in enumerate(re.findall(r"IA64_OPCODE\((\w+),", table))}
    target = c.compact(c.function(source, "ia64_insn_has_invalid_fp_target"))
    intervals = re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", target)
    paired = c.cases(c.switches(c.function(source, "ia64_insn_writes_predicate_pair"))[0][2])
    recipes = {}
    for op in OPCODES:
        body = c.compact(cases[op])
        call = re.fullmatch(r"gen_helper_(\w+)\(tcg_env,(.+)\);break;", body)
        c.require(call is not None, f"FP opcode is no longer an unconditional helper body: {op}")
        args = tuple(parse_argument(field, op) for field in split_arguments(call[2]))
        recipes[op] = Recipe(call[1], args,
                             register_access(source, "ia64_insn_fp_read_sets", op),
                             register_access(source, "ia64_insn_fp_write_sets", op),
                             any(ordinal[start] <= ordinal[op] <= ordinal[end] for start, end in intervals),
                             c.compact(paired.get(op, "returnfalse;")) == "returntrue;")
    return recipes


def expected_recipes():
    """Architectural operands and the frontend helper protocol for each form."""
    recipes = {}
    for op in BINARY:
        parallel = op.startswith("FP")
        maximum = op.endswith("MAX")
        absolute = op in ("FPAMIN", "FPAMAX")
        mode = (f".literal {int(maximum)}", f".literal {int(absolute)}") if parallel else ()
        recipes[op] = Recipe("fpminmax" if parallel else op.lower(),
                             (".destination", ".first", ".second", *mode, ".status"),
                             (".first", ".second"), (".destination",))
    for op, helper in TERNARY.items():
        regs = (".first", ".second", ".third")
        mode = {"FPMA": (".literal 0",), "FPMS": (".literal 1",), "FPNMA": (".literal 2",)}.get(op, ())
        recipes[op] = Recipe(helper, (".destination", *regs, *mode, ".status"), regs, (".destination",))
    unary = (".first",)
    dest = (".destination",)
    recipes["FSELECT"] = Recipe("fselect", (*dest, ".first", ".second", ".third"),
                                (".first", ".second", ".third"), dest)
    recipes["FCVT_XF"] = Recipe("fcvt_xf", (*dest, *unary), unary, dest)
    recipes["FCVT_FX"] = Recipe("fcvt_fx", (*dest, *unary, ".literal 0", ".truncate", ".status"),
                               unary, dest)
    recipes["FCVT_FXU"] = Recipe("fcvt_fx", (*dest, *unary, ".literal 1", ".truncate", ".status"),
                                unary, dest)
    left_right = (".first", ".second")
    recipes["FPACK"] = Recipe("fpack", (*dest, *left_right), left_right, dest)
    recipes["FPCMP"] = Recipe("fpcmp", (*dest, *left_right, ".immediate", ".status"), left_right, dest)
    recipes["FPCVT"] = Recipe("fpcvt", (*dest, *unary, ".unsignedMode", ".truncate", ".status"), unary, dest)
    recipes["FCMP"] = Recipe("fcmp", (".third", ".secondPredicate", *left_right, ".immediate", ".status"),
                             left_right, (), False, True)
    recipes["FCLASS"] = Recipe("fclass", (".third", ".secondPredicate", *unary, ".immediate"),
                               unary, (), False, True)
    recipes["FRCPA"] = Recipe("frcpa", (*dest, ".third", *left_right, ".status"), left_right, dest)
    recipes["FPRCPA"] = Recipe("fprcpa", (*dest, ".secondPredicate", *left_right, ".status"), left_right, dest)
    right = (".second",)
    for op in ("FRSQRTA", "FPRSQRTA"):
        recipes[op] = Recipe(op.lower(), (*dest, ".secondPredicate", *right, ".status"), right, dest)
    return recipes


def select_helper(root):
    fp = check.load(root, "target/ia64/arch/fp.c")
    wrapper = check.load(root, "target/ia64/helper/helper-fp.c")
    recognize(wrapper, "helper_fselect", "ia64_fp_fselect(arg0, arg1, arg2, arg3, arg4);")
    recognize(fp, "ia64_fr_nat_any2",
              "return ia64_fr_nat_get(env, reg1) || ia64_fr_nat_get(env, reg2);")
    recognize(fp, "ia64_fr_nat_any3",
              "return ia64_fr_nat_any2(env, reg1, reg2) || ia64_fr_nat_get(env, reg3);")
    recognize(fp, "ia64_fr_write_nat_if_any3", """
        if (!ia64_fr_nat_any3(env, src1, src2, src3)) { return false; }
        ia64_fr_write_nat(env, dst);
        return true;
    """)
    recognize(fp, "ia64_fp_fselect", """
        uint64_t mask;
        uint64_t left;
        uint64_t right;
        if (ia64_fr_write_nat_if_any3(env, r1, r2, r3, r4)) { return; }
        mask = ia64_fr_significand(env, r2);
        left = ia64_fr_significand(env, r3);
        right = ia64_fr_significand(env, r4);
        ia64_fr_write_sig(env, r1, (left & mask) | (right & ~mask));
    """)
    return """
namespace IA64FpNativeSelect
open IA64.Floating

def cSelect (mask left right : Source) : Register :=
  if (cIsNaT mask ∨ cIsNaT left) ∨ cIsNaT right then
    cSpillResult (cSpill cNatRegister)
  else
    let m := cHelperSig mask
    cIntegerRegister ((cHelperSig left &&& m) ||| (cHelperSig right &&& ~~~m))

end IA64FpNativeSelect
"""


def lean_recipes(actual, expected):
    names = sorted({r.helper for r in (*actual.values(), *expected.values())})
    def recipe_term(recipe):
        args = ", ".join(recipe.args)
        reads = ", ".join(recipe.reads)
        writes = ", ".join(recipe.writes)
        fixed = str(recipe.fixed_destination).lower()
        pair = str(recipe.predicate_pair).lower()
        return f"⟨.{recipe.helper}, [{args}], [{reads}], [{writes}], {fixed}, {pair}⟩"

    return "\n".join([
        "namespace IA64FpPublication", "open IA64GenericTail IA64HelperEmitters",
        "inductive Helper where", *(f"  | {name}" for name in names),
        "  deriving DecidableEq", "inductive Opcode where", *(f"  | {op}" for op in actual),
        "  deriving DecidableEq",
        "structure Recipe where", "  helper : Helper", "  args : List Selector",
        "  reads : List Selector", "  writes : List Selector",
        "  fixedDestination : Bool", "  predicatePair : Bool",
        "def sourceRecipe : Opcode → Recipe",
        *(f"  | .{op} => {recipe_term(rec)}" for op, rec in actual.items()),
        "def referenceRecipe : Opcode → Recipe",
        *(f"  | .{op} => {recipe_term(rec)}" for op, rec in expected.items()),
        "theorem recipes_match (op : Opcode) : sourceRecipe op = referenceRecipe op := by",
        "  cases op <;> rfl",
        "def sourceWrapper (host : Host) : Helper → Wrapper",
        *(f"  | .{name} => compiled_{name} host" for name in names),
        "def callProtocol : Helper → Declaration",
        *(f'  | .{name} => ⟨"{name}", .noResult, .env :: List.replicate {n} .i32, 0⟩'
          for name, n in sorted({(r.helper, len(r.args)) for r in expected.values()})),
        "theorem wrapper_matches (host : Host) (helper : Helper) :",
        "    sourceWrapper host helper = IA64HelperEmitters.expected (callProtocol helper) := by",
        "  cases host <;> cases helper <;> decide",
        "end IA64FpPublication",
    ])


def check_admission(root, opcodes=OPCODES, *, gr_writers=()):
    from SlotControl.reify import fixed

    source = check.load(root, "target/ia64/translate/translate.c")
    for name, sha in (
        ("ia64_fp_reg_set", "abf85bd8b6ced94ff4c96928e02807a4b5048726fafbfe56839ecbfa986d2922"),
        ("ia64_gen_check_disabled_fp", "5a6d974dab225fecdae9cd53595ac6ff3a57c3291c7969924f88a705b5a3a28b"),
        ("ia64_gen_sync_rotating_fr", "fe994be2fb1fe76089c47f96b90d10bc38739067c55531866cb3b4057782a246"),
        ("ia64_gen_raise_exception", "be4f82afe4605984a398263e0b2ac956e2e511b313488836e1cbbba33a32b319"),
        ("ia64_gen_clear_unc_compare_targets", "04f95927e1a8f2802efc8669432d230cf2680a54ded08572dca135da849ec546"),
        ("ia64_compare_has_equal_targets", "2b32a72af4bc2466047ac4ef6969a0fff9c47275e7b2ce5772a6d6e82d230cfb"),
    ):
        fixed(source, name, sha)
    fixed(source, "ia64_insn_has_invalid_fp_target",
          "45c0306fd45d9f1874843c03e6a961af33c53e352d6c2f8597629a03bdd51be8")
    table = check.load(root, "target/ia64/decode/opcode.inc")
    c.require(all(re.search(rf"^IA64_OPCODE\({op}, FP, {str(op in gr_writers).lower()}, UNKNOWN\)$", table, re.M)
                  for op in opcodes), "Changed FP dispatch or GR target")
    for name, zero in (
        ("ia64_insn_disabled_fp_isr_flags", "0"), ("ia64_insn_is_empty_hint", "false"),
        ("ia64_insn_needs_16byte_atomics", "false"),
        ("ia64_insn_required_integer_feature", "0"), ("ia64_insn_must_start_group", "false"),
        ("ia64_insn_must_end_group", "false"), ("ia64_insn_requires_slot2", "false"),
        ("ia64_insn_has_illegal_register", "false"), ("ia64_insn_has_reserved_ar", "false"),
        ("ia64_insn_has_reserved_mask_field", "false"), ("ia64_insn_is_privileged", "false"),
        ("ia64_insn_psr_ic_must_be_clear", "false"), ("ia64_insn_may_modify_native_trap_psr", "false"),
    ):
        guard = c.compact(c.function(source, name))
        c.require(not any(f"IA64_OP_{op}" in guard for op in opcodes)
                  and guard.endswith(f"default:return{zero};}}"), f"Changed FP guard at {name}")
    c.require(not set(opcodes) & c.fast_sections(source)[2], "A FP opcode now uses the integer fast path")
    operand_types = c.compact(check.load(root, "target/ia64/decode/operand.h"))
    overlays = (
        ("Decoded", ("r1", "r2", "r3", "p1", "p2", "b1", "b2", "sf", "fp_precision"), "imm"),
        ("Common", ("destination", "source1", "source2", "auxiliary1", "auxiliary2",
                    "branch1", "branch2", "status_field", "precision"), "immediate"),
        ("Floating", ("destination", "source1", "source2", "auxiliary1", "auxiliary2",
                      "branch1", "branch2", "status_field", "precision"), "immediate"),
    )
    for view, fields, imm in overlays:
        fields = "".join(f"uint8_t{field};" for field in fields)
        c.require(f"typedefstructIA64{view}Operands{{{fields}int64_t{imm};}}IA64{view}Operands;"
                  in operand_types, f"Changed FP {view} operand view")
    header = check.load(root, "target/ia64/cpu.h")
    for name, bits in (("DFL", 18), ("DFH", 19)):
        c.require(re.search(rf"#define IA64_PSR_{name}\s+\(1ULL << {bits}\)", header),
                  f"Changed FP PSR {name}")
    for name, number in (("DISABLED_FP", 31), ("ILLEGAL", 2)):
        c.require(re.search(rf"IA64_EXCP_{name} = {number},", header),
                  f"Changed FP exception {name}")


def decoder_contracts():
    from FullDecode.forms import FP_ARITHMETIC, FP_EXTENSIONS, FP_LOGIC

    forms = FP_ARITHMETIC | FP_EXTENSIONS | FP_LOGIC
    return "\n".join([
        "namespace IA64FpPublication", "open FullDecodeSpec FullDecodeImplementation",
        "def encodingForm : Opcode → Form",
        *(f"  | .{op} => {forms[op]}" for op in OPCODES),
        "def decoder : Opcode → Word → Word → Word → BitVec 2 → Observation",
        *(f"  | .{op} => bundle{op}" for op in OPCODES),
        "theorem decoder_matches (op : Opcode) :",
        "    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm op) (decoder op) := by",
        "  cases op",
        *(f"  · exact {op}_complete" for op in OPCODES),
        "end IA64FpPublication",
    ])



def generate(root, *, extra_decoders=(), extra_helpers=(), significand=False, include_native=False):
    from Floating.memory_operands import emit

    check_admission(root)
    observed = source_recipes(root)
    expected = expected_recipes()
    helpers = sorted({recipe.helper for recipe in (*observed.values(), *expected.values())}
                     | {"sync_rotating_fr", *extra_helpers})
    aliases = "\n".join(
        f"def publish_{op} s o f host abi exit site := publication s o f host abi exit site .{op}"
        for op in OPCODES
    )
    if include_native:
        from Floating import check as semantics
        extra_decoders = (*extra_decoders, "XMA_L", "XMA_H", "XMA_HU", "XMPY_HU")
    pieces = [
        alu.generate_published(root, floating_decoders=(*OPCODES, *extra_decoders), extra_helpers=helpers),
        (HERE / "FrontendOperands.lean.inc").read_text(),
        lean_recipes(observed, expected),
        (HERE / "FrontendCall.lean.inc").read_text(),
        (HERE / "FrontendBanks.lean.inc").read_text(),
        decoder_contracts(),
        (HERE / "FrontendSlot.lean.inc").read_text(),
        emit(root, significand=significand),
        (HERE / "FrontendPublication.lean.inc").read_text(),
        "namespace IA64FpPublication\n" + aliases + "\nend IA64FpPublication",
    ]
    if include_native:
        pieces.extend([
            semantics.generate(root, selected_operations="conversion", include_decoder=False)
            .replace("import Std.Tactic.BVDecide\n", "", 1),
            (HERE / "NativeConversion.lean.inc").read_text(encoding="utf-8"),
            (HERE / "NativeClass.lean.inc").read_text(encoding="utf-8"),
            select_helper(root),
            (HERE / "NativeSelect.lean.inc").read_text(encoding="utf-8"),
        ])
    return "\n\n".join(pieces)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--coverage", action="store_true")
    args = parser.parse_args()
    if args.coverage:
        print(json.dumps({f"tcg:{op}": "FP slot through published generic TCG and typed helpers"
                          for op in OPCODES}, sort_keys=True))
        return
    program = generate(args.source_root, include_native=True)
    if args.emit_lean:
        args.emit_lean.write_text(program, encoding="utf-8")
        return
    result = check.lean(program, stack_kib=32768)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    print(f"Floating frontend: {len(OPCODES)} opcodes refine through generic TCG publication")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
