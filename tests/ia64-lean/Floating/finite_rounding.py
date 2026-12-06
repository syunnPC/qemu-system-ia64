# SPDX-License-Identifier: GPL-2.0-or-later
"""Project source-bound rounding and in-range floating result delivery."""

import re
from pathlib import Path


HERE = Path(__file__).resolve().parent
OPERATIONS = ("FADD", "FSUB", "FMPY", "FMA", "FMS", "FNMA")


def match(pattern, text, context):
    result = re.search(pattern, text)
    if result is None:
        raise ValueError(f"Unsupported floating rounding source: {context}")
    return result


def verify_routes(fp, fpgen, helpers, body):
    for opcode in OPERATIONS:
        name = opcode.lower()
        helper = {"fma": "fma4", "fnma": "fnma4"}.get(name, name)
        match(rf"caseIA64_OP_{opcode}:gen_helper_{helper}\(",
              body(fpgen, "ia64_gen_fp"), f"{opcode} TCG dispatch")
        match(rf"^ia64_fp_{helper}\(", body(helpers, f"helper_{helper}"),
              f"{opcode} helper dispatch")
        match(rf"ia64_do_{helper}\(", body(fp, f"ia64_fp_{helper}"),
              f"{opcode} operation dispatch")
        if opcode == "FMPY":
            match(r"^ia64_do_fmpy_common\(", body(fp, "ia64_do_fmpy"), opcode)
            helper = "fmpy_common"
        raw_path = ("register_muladd" if opcode in ("FMA", "FMS", "FNMA")
                    else "raw_binary")
        match(rf"if\(ia64_fp_try_{raw_path}\(", body(fp, f"ia64_do_{helper}"),
              f"{opcode} register arithmetic")

    for name in ("ia64_fp_try_raw_binary", "ia64_fp_try_raw_muladd"):
        match(r"ia64_fp_deliver_raw\(", body(fp, name), name)
    match(r"returnia64_fp_try_raw_muladd\(", body(fp, "ia64_fp_try_register_muladd"),
          "register multiply-add")

def generate_finite_rounding(fp, fpgen, helpers, body):
    def definition(source, name):
        entry = match(
            rf"(?m)^(?:static )?(?:void|bool|uint64_t|__uint128_t|IA64GenResult) "
            rf"{name}\s*\([^;{{}}]*\)\s*\{{", source, name)
        return body(source[entry.start():], name)

    verify_routes(fp, fpgen, helpers, definition)
    fraction = definition(fp, "ia64_fp_raw_set_fraction")
    half_bit = match(
        r"^constuint64_thalf=1ULL<<(\d+);raw->tail=fraction!=0\|\|tail;"
        r"raw->half_greater=fraction>half\|\|\(fraction==half&&tail\);"
        r"raw->half_equal=fraction==half&&!tail;$",
        fraction, "fraction classification")[1]
    rounding = definition(fp, "ia64_fpswa_round_right")
    match(
        r"^__uint128_tupper;uint64_tdiscarded=0;uint64_thalf=0;boolround_up=false;"
        r"if\(shift==0\)\{upper=raw->mant;\*inexact=raw->tail;"
        r"if\(rounding==0&&raw->tail\)\{round_up=raw->half_greater\|\|"
        r"\(raw->half_equal&&\(raw->mant&1\)\);\}\}"
        r"elseif\(shift<64\)\{upper=raw->mant>>shift;"
        r"discarded=raw->mant&\(\(1ULL<<shift\)-1\);half=1ULL<<\(shift-1\);"
        r"\*inexact=discarded!=0\|\|raw->tail;if\(rounding==0&&\*inexact\)\{"
        r"round_up=discarded>half\|\|"
        r"\(discarded==half&&\(raw->tail\|\|\(\(uint64_t\)upper&1\)\)\);\}\}"
        r"elseif\(shift==64\)\{[^{}]*\{[^{}]*\}\}else\{[^{}]*\}"
        r"(?=if\(\*inexact&&rounding!=0\))",
        rounding, "normalized significand branches")
    down, up = match(
        r"if\(\*inexact&&rounding!=0\)\{round_up="
        r"\(rounding==(\d+)&&raw->sign\)\|\|\(rounding==(\d+)&&!raw->sign\);\}"
        r"if\(round_up\)\{upper\+\+;\}\*fpa=round_up;returnupper;$",
        rounding, "directed rounding and return").groups()

    match(r"(?m)^#define IA64_FP_WRE_EXP_MASK\s+0x1ffff\s*$", fp,
          "register exponent mask")
    delivery = definition(fp, "ia64_fp_deliver_raw")
    match(r"uint32_trounding=\(controls>>4\)&3;", delivery, "rounding control field")
    match(
        r"precision_shift=64-precision_bits;rounded="
        r"ia64_fpswa_round_right\(&raw,precision_shift,rounding,&inexact,&fpa\);"
        r"result_exp=raw.exp;if\(rounded==\(\(__uint128_t\)1<<precision_bits\)\)"
        r"\{rounded>>=1;result_exp\+\+;\}"
        r"result_mant=\(uint64_t\)rounded<<precision_shift;",
        delivery, "round and normalize carry")
    match(
        r"elseif\(inexact\)\{soft=float_flag_inexact;\}"
        r"ia64_fr_write_ext\(env,r1,raw.sign,"
        r"\(uint32_t\)result_exp&IA64_FP_WRE_EXP_MASK,result_mant\);"
        r"env->fp.transaction.trap_fpa=fpa;if\(soft!=0\)"
        r"\{float_raise\(soft,&env->fp.fp_status\);\}returntrue;$",
        delivery, "in-range delivery")
    inexact_bit = match(
        r"if\(soft&\(float_flag_inexact\|float_flag_output_denormal_flushed\)\)"
        r"\{flags\|=1U<<(\d+);\}returnflags;$",
        definition(fp, "ia64_fp_soft_flags_to_ia64"), "architectural inexact flag")[1]
    widths = match(
        r"if\(precision==1\)\{precision_bits=(\d+);.*?"
        r"elseif\(precision==2\)\{precision_bits=(\d+);.*?"
        r"elseif\(precision==0\)\{switch\(\(controls>>2\)&3\)"
        r"\{case0:precision_bits=(\d+);break;"
        r"case2:precision_bits=(\d+);break;case3:precision_bits=(\d+);break;",
        delivery, "precision selection").groups()
    if widths != ("24", "53", "24", "53", "64"):
        raise ValueError(f"Unexpected finite rounding precisions: {widths}")
    return (HERE / "FiniteRounding.lean.inc").read_text(encoding="utf-8") + f"""
namespace IA64.Floating.FiniteRounding

def sourceRound (shift : Nat) (mant nextBits : BitVec 64)
    (more negative : Bool) (mode : BitVec 2) : Rounded :=
  let half : BitVec 64 := 1 <<< {half_bit}
  let tail := nextBits != 0 || more
  let halfGreater := nextBits > half || (nextBits == half && more)
  let halfEqual := nextBits == half && !more
  let upper := (mant >>> shift).zeroExtend 128
  let discarded := mant &&& ((1 <<< shift) - 1)
  let inexact := if shift == 0 then tail else discarded != 0 || tail
  let nearest := if shift == 0 then
      tail && (halfGreater || (halfEqual && mant.getLsbD 0))
    else
      let half : BitVec 64 := 1 <<< (shift - 1)
      inexact && (discarded > half ||
        (discarded == half && (tail || upper.getLsbD 0)))
  let increment := if mode == 0 then nearest
    else inexact && ((mode == {down} && negative) || (mode == {up} && !negative))
  (upper + if increment then 1 else 0, inexact, increment)

def sourceDelivery (bits : Nat) (exponent : BitVec 17) (rounded : Rounded) :
    Delivery :=
  let carry := rounded.1 == (1 <<< bits)
  let normalized := if carry then rounded.1 >>> 1 else rounded.1
  let result := normalized.truncate 64 <<< (64 - bits)
  let flags := if rounded.2.1 then (1 <<< {inexact_bit} : BitVec 6) else 0
  (exponent + if carry then 1 else 0, result, flags, rounded.2.2)

""" + "\n".join(precision_theorem(n) for n in (24, 53, 64)) + """
end IA64.Floating.FiniteRounding
"""


def precision_theorem(bits):
    return f"""
theorem rounding{bits} (mant nextBits : BitVec 64) (more negative : Bool) (mode : BitVec 2) :
    sourceRound {64 - bits} mant nextBits more negative mode =
      specification {bits} mant nextBits more negative mode := by
  apply Prod.ext <;> simp only [sourceRound, specification, directed, Prod.fst, Prod.snd]
  · bv_decide
  · apply Prod.ext <;> bv_decide

theorem delivery{bits} (mant nextBits : BitVec 64) (exponent : BitVec 17)
    (more negative : Bool) (mode : BitVec 2) :
    sourceDelivery {bits} exponent (sourceRound {64 - bits} mant nextBits more negative mode) =
      specificationDelivery {bits} exponent (specification {bits} mant nextBits more negative mode) := by
  rw [rounding{bits}]
  apply Prod.ext
  · simp only [sourceDelivery, specificationDelivery, Prod.fst]
    unfold specification directed
    bv_decide
  · apply Prod.ext
    · simp only [sourceDelivery, specificationDelivery, Prod.snd, Prod.fst]
      unfold specification directed
      bv_decide
    · rfl
"""
