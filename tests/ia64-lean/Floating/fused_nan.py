#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify scalar fused-arithmetic NaN priority and the SoftFloat Invalid flag."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def require(pattern, text, description):
    found = re.search(pattern, text)
    if found is None:
        raise ValueError(f"Unsupported FMA NaN source: {description}")
    return found


def generate(root):
    def read(name):
        return (root / name).read_text(encoding="utf-8")

    def compact(text):
        return re.sub(r"\s+|/\*.*?\*/|//[^\n]*", "", text, flags=re.S)

    def body(text, name):
        return compact(require(
            rf"(?ms)^(?:static (?:inline )?)?[\w *]+\s{name}\s*\([^;{{}}]*\)\s*\{{(.*?)^\}}",
            text, name)[1])

    fp = read("target/ia64/arch/fp.c")
    reg = read("target/ia64/fpreg.h")
    helper = read("target/ia64/helper/helper-fp.c")
    translator = compact(read("target/ia64/translate/gen-fp.c"))
    special = int(require(r"#define IA64_FP_REG_SPECIAL_EXP (0x[\da-f]+)",
                          reg, "register special exponent")[1], 16)
    integer = require(r"#define IA64_FP_SIGNIFICAND_INTEGER_BIT \(1ULL << (\d+)\)",
                      reg, "integer bit")[1]
    invalid = int(require(r"float_flag_invalid\s*=\s*(0x[\da-f]+)",
                          read("include/fpu/softfloat-types.h"), "invalid bit")[1], 16)
    require(r"^status->float_exception_flags\|=flags;$",
            body(read("include/fpu/softfloat.h"), "float_raise"), "SoftFloat flag accumulation")

    for opcode, name in (("FMA", "fma4"), ("FMS", "fms"), ("FNMA", "fnma4")):
        require(rf"caseIA64_OP_{opcode}:gen_helper_{name}\(tcg_env,"
                r"tcg_constant_i32\(op->destination\),tcg_constant_i32\(op->source1\),"
                r"tcg_constant_i32\(op->source2\),tcg_constant_i32\(op->auxiliary1\),"
                r"ia64_fp_context\(insn\)\);", translator, opcode)
        require(rf"^ia64_fp_{name}\(arg0,arg1,arg2,arg3,arg4,arg5\);$",
                body(helper, f"helper_{name}"), name)
        require(rf"ia64_do_{name}\(env,r1,r2,r3,r4,ia64_fp_context_sf\(context\),"
                r"ia64_fp_context_precision\(context\)\);", body(fp, f"ia64_fp_{name}"), name)
        require(r"if\(ia64_fp_try_register_muladd\(env,r1,r2,r3,r4,sf,precision,"
                r"IA64_FP_\w+\)\)\{return;\}", body(fp, f"ia64_do_{name}"), name)

    require(r"if\(\(precision!=1&&precision!=2\)\|\|[^{}]+\)\{returnfalse;\}",
            body(fp, "ia64_fp_try_ieee_muladd"), "optional IEEE path precision guard")
    register = body(fp, "ia64_fp_try_register_muladd")
    require(r"^IA64FPRegisterFormataddend=ia64_fr_raw_register_format\(env,r2\);"
            r"IA64FPRegisterFormatleft;IA64FPRegisterFormatright;"
            r"left=r3==r2\?addend:ia64_fr_raw_register_format\(env,r3\);"
            r"if\(r4==r2\)\{right=addend;\}elseif\(r4==r3\)\{right=left;\}"
            r"else\{right=ia64_fr_raw_register_format\(env,r4\);\}"
            r"if\(ia64_fp_handle_muladd_special\(env,sf,r1,r2,&addend,&left,&right,op\)\)"
            r"\{returntrue;\}", register, "architectural operand roles")
    require(r"if\(ia64_fp_handle_nan\(env,r1,right,addend,left\)\)\{returntrue;\}",
            body(fp, "ia64_fp_handle_muladd_special"), "F4/F2/F3 NaN dispatch")

    require(r"^returnfmt->exp==IA64_FP_REG_SPECIAL_EXP&&"
            r"!\(fmt->mant&IA64_FP_SIGNIFICAND_INTEGER_BIT\);$",
            body(fp, "ia64_fp_register_format_is_unsupported"), "unsupported classification")
    require(r"^returnfmt->exp==IA64_FP_REG_SPECIAL_EXP&&"
            r"\(fmt->mant&IA64_FP_SIGNIFICAND_INTEGER_BIT\)&&"
            r"fmt->mant!=IA64_FP_SIGNIFICAND_INTEGER_BIT;$",
            body(fp, "ia64_fp_register_format_is_supported_nan"), "supported NaN classification")
    quiet = require(r"^returnia64_fp_register_format_is_supported_nan\(fmt\)&&"
                    r"!\(fmt->mant&\(UINT64_C\(1\)<<(\d+)\)\);$",
                    body(fp, "ia64_fp_register_format_is_snan"), "signaling NaN bit")[1]
    handler = body(fp, "ia64_fp_handle_nan")
    silence = require(
        r"^constIA64FPRegisterFormat\*operands\[\]=\{first,second,third\};"
        r"constIA64FPRegisterFormat\*nan=NULL;boolunsupported=false;boolsignaling=false;"
        r"unsignedi;for\(i=0;i<ARRAY_SIZE\(operands\);i\+\+\)\{"
        r"constIA64FPRegisterFormat\*value=operands\[i\];if\(value==NULL\)\{continue;\}"
        r"unsupported\|=ia64_fp_register_format_is_unsupported\(value\);"
        r"signaling\|=ia64_fp_register_format_is_snan\(value\);"
        r"if\(nan==NULL&&ia64_fp_register_format_is_supported_nan\(value\)\)\{nan=value;\}\}"
        r"if\(unsupported\|\|signaling\)\{float_raise\(float_flag_invalid,&env->fp.fp_status\);\}"
        r"if\(unsupported\)\{ia64_fr_write_floatx80\(env,r1,"
        r"floatx80_default_nan\(&env->fp.fp_status\)\);returntrue;\}"
        r"if\(nan!=NULL\)\{ia64_fr_write_ext\(env,r1,nan->sign,IA64_FP_REG_SPECIAL_EXP,"
        r"nan->mant\|\(UINT64_C\(1\)<<(\d+)\)\);returntrue;\}returnfalse;$",
        handler, "left-to-right NaN scan")[1]
    return (HERE / "FusedNaN.lean.inc").read_text(encoding="utf-8").format(
        special=special, integer=integer, quiet=quiet, silence=silence, invalid=invalid)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    args = parser.parse_args()
    try:
        text = generate(args.source_root.resolve())
        with tempfile.TemporaryDirectory(prefix="ia64-fused-nan-") as temp:
            module = Path(temp) / "FusedNaN.lean"
            module.write_text(text, encoding="utf-8")
            subprocess.run(["lake", "env", "lean", "-DwarningAsError=true", str(module)],
                           cwd=HERE.parent, check=True)
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"FMA NaN check failed: {exc}\n")
    print("IA-64 scalar FMA/FMS/FNMA register-path NaN propagation and Invalid verified")


if __name__ == "__main__":
    main()
