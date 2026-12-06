#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify the scalar F8 min/max helpers against an IA-64 register/FPSR model."""

import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Floating.check import ROOT, body, generate as floating, get_match, run_lean, uncomment
from Functions.source import compact
from merge import expect

FORMS = ("fmin", "fmax", "famin", "famax")

# The Lean implementation is a manual projection. Fail closed if any of the
# selected C bodies change, including the abort and backup paths.
SOURCE_BODIES = {
    "target/ia64/arch/fp.c": {
        "ia64_fminmax": "1f3b4509ccd573c884a3594f69a3727d6c6855388da264d6ad82c8a08d2cada7",
        "ia64_fr_nat_any2": "3bd5eb5f48114ca29529f35ad68c694de00637224ce3d197f68e4cc33bc551df",
        "ia64_fr_write_nat_if_any2": "4a7e3c94cad5e4f7c47f4177f1c5df6e2e48aa5b27105bf9dad4c816e2d566b0",
        "ia64_fr_raw_register_format": "d424b4e9a89f4d34a4a82aa72184776ad5ccd1dc1a174e2651b9dab4d0379b6d",
        "ia64_fp_register_format_is_zero": "4c57734072081ab19943b9353bbc56a3b9660aafe5a9e6cbdb54aafc36f8106a",
        "ia64_fp_register_format_is_infinity": "37f74b72b598f4f5145c5df26b2b86a100365aaba2c9065b29ad2b82eef19848",
        "ia64_fp_register_format_is_nan": "235e59950b0770510bc57500a0f6e551f679740662d201877d9e34c02d6dd024",
        "ia64_fp_register_format_is_unsupported": "a19e996f2304b0c729a23ec451162bfbb578f7750e7fdca36ac66915b333ebaf",
        "ia64_fp_register_format_is_supported_nan": "898a1d15dd035b6e2987340f0dff88e9765f07567b65332342ad16894f281701",
        "ia64_fp_register_format_is_snan": "f4c7ea2980fac253fed7c40d35e0462f94dad3eddb17a716a4605f5a6cd718df",
        "ia64_fp_register_format_is_unnormal": "5190ee9a1199fcb54b34f08bc97570c45aae1ffe5052adcc9897e69d925a5bef",
        "ia64_fp_note_unnormal_operand": "b48d70d029daf3dda378d014fadb1e67e5fe58c891cdc74bc00416b5a4ff869d",
        "ia64_fp_register_magnitude_compare": "b1e1618bd4ad2e45540d1927cf46e8401d34c73cc39b6e395e88f88a0ba54df7",
        "ia64_fp_register_compare": "8a916162fd64352c9d55d33402dfed0866f3abae8b9b310afd0be5eefdba844f",
        "ia64_fp_compare_exception_check": "d7c616004418ca857edb0965199b2ac7de5858ff41f8f7ca46b1575de36c8d36",
        "ia64_fr_copy": "c37a8a224c26b675b83f8d9b1b599124884d747e548d0c9b31110a5b75af41bf",
        "ia64_fr_write": "f5df77c893594ee7edff01c650b6fd2d8bd192ec489c62527c54ce0c1bda2a63",
        "ia64_fr_write_ext": "fc749c3b2d4dcdaa30873a43a5a414be30d4bbadbc91345978a7e8eda712eefa",
        "ia64_fr_write_sig": "1902a1fa6357708aadea6ca15a0a8f7d80d6bd3fa254beafef52d38c66ce90fa",
        "ia64_fr_ext_get": "7c0a06a9426482e0416cc467e97d8a9bf560761d96a7757fccd72cf3b83254ec",
        "ia64_fr_sig_get": "eec4bfa3469f1b2d761f10e9bbafd284e0ac56539b5bf56cde67cec7d30e2ce7",
        "ia64_fr_int_origin_get": "ab637a65107f427e096aaf672facb49abdc151da39c18f911add8f3a4904cc49",
        "ia64_fp_context_sf": "652deec1fe7a4b2e27e93f8877747764992215094824a0d9da705f936c3d547a",
        "ia64_fp_context_precision": "824af622f0049eb8f84dfac2083b1939d29e458eb24cc2985737c6b873b54fe0",
        "ia64_fp_begin_context": "a7181217e666be6ad0d4705d09723d1091de1f292e71ccee0891b3749442df2b",
        "ia64_fp_end_context": "6f414e334e067d52a00a5ebe3be84ee64e942970cd5186b45654aa3fba2a6923",
        "ia64_fpsr_sf_shift": "8ea53bba0c5848fef0cedf4024d963fb975f726d7ade58e0e9368736a5fa8215",
        "ia64_fpsr_sf_controls": "307d5e83964c1b02fdf225ee7d0c73b8debed845d813ac35aee140150dea9830",
        "ia64_fp_active_traps": "4ad664fd2cc5a105c3b934c0fbc1ca132b06d14ac7529a9b3ed46dbe85fbb263",
        "ia64_fp_soft_flags_to_ia64": "0f517ef514850b8b10e6d63c1560e5e0d1b090a6709dcc5a3e1c3f9e4a07a4d1",
        "ia64_fp_begin": "b68a0bd84df6a9a66f5892d0d2d43995616b2f5acc39b420ffc306dce27b5daf",
        "ia64_fp_end": "b02cab88903c9127c69713615464492065e9536d649c27d094bda4b143866473",
        "ia64_fp_backup_bitmap_bit": "4fa9a0010fbf87856b0cee8ce5929bc13869722e724d3f902cb401d5bc73fb7e",
        "ia64_fp_backup_fr": "d77ee4bee9c1cdf812babb574c0a67299e6dec5a5550bd9d9f744715a067151d",
        "ia64_fp_restore_state": "c9814eb15b84b2affde5c876695cd114719396e1a7a0aea38e8cc7b35a0b0788",
        "ia64_raise_fp_fault": "073d07e7a7732023e10efa99c5730c515d0c411a19dd2410e38130cbc715f70f",
    },
    "target/ia64/fpreg.h": {
        "ia64_fpreg_from_binary64": "6808caeb8dc108ec58d06bd9d2b46168166d72fe2e8df7838e02de534f7255ea",
    },
    "target/ia64/arch/exception.c": {
        "ia64_raise_exception": "33695fc8b6776e719e55aca247cd296d54bd793549ba9d05c788c0d509718613",
    },
    "include/qemu/host-utils.h": {
        "clz64": "4829f941da5e1a7557d361708d9b53ac389a7d863fe0e0cbb9b1f22c5cd5846a",
        "ctz64": "3f45d1f171977802a75970592c9d2bc8f441d7d2a998a5c4cf6cf95775278b62",
    },
    "include/fpu/softfloat.h": {
        "float_raise": "595580b846c38abd6f9545de884618772902d0cdffb7d651b45009a62643bbd5",
    },
    "include/fpu/softfloat-helpers.h": {
        "set_float_exception_flags": "143f222e492b410e8e9eab337b7f8ad394d8cbbb491f5987b907227e0b4704a2",
        "get_float_exception_flags": "f8b009f4d89e74af713c0f2e5af35b5a89a3ab58fb65bb81f9ba6f5d9882fba2",
    },
}


def generate(root):
    def read(path):
        return uncomment((root / path).read_text(encoding="utf-8"))

    for path, functions in SOURCE_BODIES.items():
        source = read(path)
        for name, expected in functions.items():
            if hashlib.sha256(body(source, name).encode()).hexdigest() != expected:
                raise ValueError(f"unrecognized C body in {path}: {name}")

    fp = read("target/ia64/arch/fp.c")
    cpu = read("target/ia64/cpu.h")
    fpreg = read("target/ia64/fpreg.h")
    helper = read("target/ia64/helper/helper-fp.c")
    trans = read("target/ia64/translate/gen-fp.c")
    for source, constants in (
        (fp, {
            "IA64_FPSR_SF0_SHIFT": "6",
            "IA64_FPSR_SF_BITS": "13",
            "IA64_FPSR_SF_FLAGS_SHIFT": "7",
            "IA64_FPSR_SF_CONTROLS_MASK": "0x7fULL",
            "IA64_FPSR_SF_TD": "(1U << 6)",
            "IA64_FPSR_TRAPS_MASK": "0x3fULL",
        }),
        (cpu, {"IA64_FP_CONTEXT_SF_MASK": "0x3u", "IA64_FP_CONTEXT_PREC_SHIFT": "2"}),
        (fpreg, {
            "IA64_FP_REG_SPECIAL_EXP": "0x1ffff",
            "IA64_FP_SIGNIFICAND_INTEGER_BIT": "(1ULL << 63)",
        }),
    ):
        for name, expected in constants.items():
            value, = get_match(rf"(?m)^#define +{name} +([^\n]+)$", source, name).groups()
            expect(compact(value), compact(expected), name)

    get_match(
        r"typedef struct IA64FPRegisterFormat\s*\{\s*bool sign;\s*uint32_t exp;\s*"
        r"uint64_t mant;\s*\} IA64FPRegisterFormat;",
        fp, "F8 register field widths")
    flag_types = read("include/fpu/softfloat-types.h")
    for flag, value in (
        ("invalid", "0001"), ("divbyzero", "0002"), ("overflow", "0004"),
        ("underflow", "0008"), ("inexact", "0010"),
        ("input_denormal_flushed", "0020"), ("output_denormal_flushed", "0040"),
        ("input_denormal_used", "4000"),
    ):
        get_match(rf"\bfloat_flag_{flag}\s*=\s*0x{value},",
                  flag_types, f"SoftFloat flag {flag}")
    expect(body(trans, "ia64_fp_context"),
           "constIA64FloatingOperands*op=&insn->operands.floating;"
           "returntcg_constant_i32(IA64_FP_CONTEXT(op->status_field,op->precision));",
           "F8 TCG context")
    expect(compact(get_match(r"(?m)^#define IA64_FP_CONTEXT\(sf, precision\) ([^\n]*\n[^\n]*\n[^\n]*)",
                             cpu, "F8 context encoding")[1]).replace("\\", ""),
           "(((sf)&IA64_FP_CONTEXT_SF_MASK)|((precision)<<IA64_FP_CONTEXT_PREC_SHIFT))",
           "F8 context encoding")
    wrapper, = get_match(
        r"(?m)^#define IA64_DEFINE_FP_BINARY_WRAPPER\(name\)([^\n]*\n(?:[^\n]*\\\n)*[^\n]*)",
        fp, "F8 wrapper macro").groups()
    expect(compact(wrapper).replace("\\", ""),
           "voidia64_fp_##name(CPUIA64State*env,uint32_tr1,uint32_tr2,uint32_tr3,"
           "uint32_tcontext){ia64_fp_begin_context(env,context);"
           "ia64_do_##name(env,r1,r2,r3,ia64_fp_context_sf(context));"
           "ia64_fp_end_context(env,context);}", "F8 wrapper macro")

    translate = read("target/ia64/translate/translate.c")
    helpers = read("target/ia64/helper.h")
    opcodes = read("target/ia64/decode/opcode.inc")
    names = re.findall(r"(?m)^IA64_OPCODE\((\w+),", opcodes)
    banks = {}
    for direction, ending in (
        ("read", "sets=ia64_fp_reg_set(insn->operands.common.source1);"
                 "sets|=ia64_fp_reg_set(insn->operands.common.source2);returnsets;"),
        ("write", "returnia64_fp_reg_set(insn->operands.common.destination);"),
    ):
        banks[direction], = get_match(
            r"((?:caseIA64_OP_\w+:)+)" + re.escape(ending),
            body(translate, f"ia64_insn_fp_{direction}_sets"), f"F8 {direction} banks").groups()

    helper_gen = read("include/exec/helper-gen.h.inc")
    helper_head = read("include/exec/helper-head.h.inc")
    helper_info = read("include/exec/helper-info.c.inc")
    get_match(
        re.escape("tcg_gen_call5(glue(helper_info_,name).func,&glue(helper_info_,name),"
                  "dh_retvar(ret),dh_arg(t1,1),dh_arg(t2,2),dh_arg(t3,3),dh_arg(t4,4),dh_arg(t5,5));"),
        compact(helper_gen).replace("\\", ""), "F8 generic TCG call emitter")
    get_match(
        re.escape("#defineDEF_HELPER_5(name,ret,t1,t2,t3,t4,t5)"
                  "DEF_HELPER_FLAGS_5(name,0,ret,t1,t2,t3,t4,t5)"),
        compact(helper_head).replace("\\", ""), "F8 ordinary helper flags")
    get_match(r"(?m)^#define dh_retvar_void NULL$", helper_head, "F8 void helper result")
    get_match(
        re.escape("TCGHelperInfoglue(helper_info_,NAME)={.func=HELPER(NAME),.name=str(NAME),"
                  ".flags=FLAGS|dh_callflag(RET),.typemask=dh_typemask(RET,0)|dh_typemask(T1,1)|"
                  "dh_typemask(T2,2)|dh_typemask(T3,3)|dh_typemask(T4,4)|dh_typemask(T5,5)};"),
        compact(helper_info).replace("\\", ""), "F8 generic TCG helper metadata")
    tcg = read("tcg/tcg.c")
    expect(body(tcg, "tcg_gen_call5"),
           "TCGTemp*args[5]={t1,t2,t3,t4,t5};tcg_gen_callN(func,info,ret,args);",
           "F8 generic TCG call operands")

    call = body(tcg, "tcg_gen_callN")
    get_match(re.escape("op=tcg_op_alloc(INDEX_op_call,total_args);"), call, "F8 TCG call opcode")
    get_match(re.escape("op->args[pi++]=(uintptr_t)func;op->args[pi++]=(uintptr_t)info;"),
              call, "F8 TCG helper identity")
    fp_dispatch = body(trans, "ia64_gen_fp")
    get_match(re.escape("constIA64FloatingOperands*op=&insn->operands.floating;switch(insn->opcode){"),
              fp_dispatch, "F8 operand view and opcode dispatch")

    modes = []
    bindings = []
    for form in FORMS:
        opcode = form.upper()
        get_match(rf"(?m)^IA64_OPCODE\({opcode},\s*FP,\s*false,\s*UNKNOWN\)$",
                  opcodes, f"F8 TCG generator {form}")
        if not names.index("FMERGE_S") <= names.index(opcode) <= names.index("FPRCPA"):
            raise ValueError(f"{opcode} excluded from the fixed FP destination check")
        for direction, block in banks.items():
            if f"caseIA64_OP_{opcode}:" not in block:
                raise ValueError(f"{opcode} excluded from the FP {direction} bank checks")
        get_match(rf"(?m)^DEF_HELPER_5\({form},\s*void,\s*env,"
                  r"\s*i32,\s*i32,\s*i32,\s*i32\)$", helpers, f"F8 helper ABI {form}")
        get_match(rf"(?m)^IA64_DEFINE_FP_BINARY_WRAPPER\({form}\)$", fp, form)
        expect(body(helper, f"helper_{form}"), f"ia64_fp_{form}(arg0,arg1,arg2,arg3,arg4);",
               f"F8 helper {form}")
        dispatch = (
            f"caseIA64_OP_{form.upper()}:gen_helper_{form}(tcg_env,tcg_constant_i32(op->destination),"
            "tcg_constant_i32(op->source1),tcg_constant_i32(op->source2),ia64_fp_context(insn));break;"
        )
        get_match(re.escape(dispatch), fp_dispatch, f"F8 dispatch {form}")
        max_mode, abs_mode = get_match(
            r"ia64_fminmax\(env,r1,r2,r3,(true|false),(true|false),sf\);",
            body(fp, f"ia64_do_{form}"), f"F8 mode {form}", full=True).groups()
        modes.append(f"  | .{form} => ({max_mode}, {abs_mode})\n")
        bindings.append(f"""
theorem {form} (low high ip : Word) (slot : BitVec 2)
    (context : XmaContext) (read : BitVec 7 → Source) (s : State)
    (encoded : encoding .{form} low high slot) (sound : XmaEntryFacts context (f8Projection s)) :
    let decoded := fields (FullDecodeSpec.slotBits low high slot) ip slot
    (prepareF2 context.predicates s.psr decoded.fp = .dispatch → SourceFacts s read decoded) →
    cBundle .{form} low high ip slot context read s = sdmBundleStep .{form} decoded context.predicates s :=
  bundle_refines .{form} low high ip slot context read s encoded sound
""")

    return (
        floating(root, decoder_opcodes=(form.upper() for form in FORMS))
        + (HERE / "MinMaxSpec.lean.inc").read_text(encoding="utf-8")
        + "\nnamespace IA64.Floating.MinMax\n"
        + "def cMode : Form → Bool × Bool\n" + "".join(modes)
        + "end IA64.Floating.MinMax\n"
        + (HERE / "MinMaxLift.lean.inc").read_text(encoding="utf-8")
        + (HERE / "MinMaxProof.lean.inc").read_text(encoding="utf-8")
        + (HERE / "MinMaxFrontend.lean.inc").read_text(encoding="utf-8")
        + "\nnamespace IA64.Floating.MinMax\n"
        + "".join(bindings)
        + "end IA64.Floating.MinMax\n"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    source = generate(args.source_root.resolve())
    if args.emit_lean:
        args.emit_lean.write_text(source, encoding="utf-8")
        return
    with tempfile.TemporaryDirectory(prefix="ia64-minmax-lean-") as temporary:
        work = Path(temporary)
        proof = work / "MinMaxSource.lean"
        proof.write_text(source, encoding="utf-8")
        run_lean(work, proof, "-DwarningAsError=true")
    print("IA-64 F8 min/max bundle, TCG helper request, FR and FPSR projections verified")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        raise SystemExit(f"IA-64 F8 min/max check failed: {exc}") from None
