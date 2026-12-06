# SPDX-License-Identifier: GPL-2.0-or-later
"""Project the finite multiply-add product placement and alignment."""

from pathlib import Path
import re


HERE = Path(__file__).resolve().parent


def extract(pattern, text, name):
    match = re.search(pattern, text)
    if match is None:
        raise ValueError(f"Unsupported finite accumulator source: {name}")
    return match


def generate_finite_accumulator(fp, body):
    muladd = body(fp, "ia64_fp_static_muladd_raw")
    extract(r"IA64FPWideproduct=\{0\};IA64FPWideaddend_value=\{0\};",
            muladd, "zeroed accumulator limbs")
    extract(r"exact_product=\(__uint128_t\)left\.mant\*right\.mant;",
            muladd, "64 by 64 significand multiply")
    top, shift = extract(
        r"product_exp=left\.exp\+right\.exp-IA64_FP_WRE_BIAS;"
        r"if\(exact_product>>(\d+)\)\{product\.high=exact_product;product_exp\+\+;\}"
        r"else\{product\.high=exact_product<<(\d+);\}", muladd, "product placement").groups()
    addend = extract(r"addend_value\.high=\(__uint128_t\)addend\.mant<<(\d+);",
                     muladd, "addend placement")[1]
    extract(
        r"result_exp=MAX\(product_exp,addend\.exp\);"
        r"product_aligned=ia64_fp_wide_shift_right\(product,result_exp-product_exp,"
        r"&product_discarded\);addend_aligned=ia64_fp_wide_shift_right\(addend_value,"
        r"result_exp-addend\.exp,&addend_discarded\);", muladd, "alignment route")
    mid, cross, exact, max_width, high = extract(
        r"^IA64FPWideresult=\{0\};__uint128_tmask;uint32_thigh_shift;"
        r"if\(shift==0\)\{\*discarded=false;returnvalue;\}"
        r"if\(shift<(\d+)\)\{mask=\(\(\(__uint128_t\)1<<shift\)-1\);"
        r"\*discarded=\(value\.low&mask\)!=0;result\.high=value\.high>>shift;"
        r"result\.low=\(value\.high<<\((\d+)-shift\)\)\|\(value\.low>>shift\);"
        r"returnresult;\}if\(shift==(\d+)\)\{\*discarded=value\.low!=0;"
        r"result\.low=value\.high;returnresult;\}"
        r"if\(shift<(\d+)\)\{high_shift=shift-(\d+);"
        r"mask=\(\(\(__uint128_t\)1<<high_shift\)-1\);"
        r"\*discarded=value\.low!=0\|\|\(value\.high&mask\)!=0;"
        r"result\.low=value\.high>>high_shift;returnresult;\}"
        r"\*discarded=!ia64_fp_wide_is_zero\(&value\);returnresult;$",
        body(fp, "ia64_fp_wide_shift_right"), "two-limb alignment").groups()
    extract(r"^returnvalue->high==0&&value->low==0;$",
            body(fp, "ia64_fp_wide_is_zero"), "zero classification")

    extract(
        r"^IA64FPWideresult;__uint128_thigh_sum;boollow_carry;"
        r"result\.low=left\.low\+right\.low;low_carry=result\.low<left\.low;"
        r"high_sum=left\.high\+right\.high;\*carry=high_sum<left\.high;"
        r"result\.high=high_sum\+low_carry;\*carry\|=result\.high<high_sum;returnresult;$",
        body(fp, "ia64_fp_wide_add"), "two-limb addition and carry")
    extract(
        r"^IA64FPWideresult;boolborrow=left\.low<right\.low;"
        r"result\.low=left\.low-right\.low;result\.high=left\.high-right\.high-borrow;"
        r"returnresult;$", body(fp, "ia64_fp_wide_sub"), "two-limb subtraction and borrow")
    extract(r"^if\(value->low--==0\)\{value->high--;\}$",
            body(fp, "ia64_fp_wide_decrement"), "two-limb decrement")

    mantissa_shift = extract(
        r"raw->mant=value\.high>>(\d+);"
        r"ia64_fp_raw_set_fraction\(raw,\(uint64_t\)value\.high,"
        r"value\.low!=0\|\|fractional_tail\);$",
        body(fp, "ia64_fp_wide_to_raw"), "normalized accumulator extraction")[1]
    extract(r"result=ia64_fp_wide_add\(product_aligned,addend_aligned,&carry\);",
            muladd, "signed magnitude addition route")
    extract(r"result=ia64_fp_wide_sub\(product_aligned,addend_aligned\);"
            r"if\(addend_discarded\)\{ia64_fp_wide_decrement\(&result\);\}",
            muladd, "product-dominant subtraction route")
    extract(r"result=ia64_fp_wide_sub\(addend_aligned,product_aligned\);"
            r"if\(product_discarded\)\{ia64_fp_wide_decrement\(&result\);\}",
            muladd, "addend-dominant subtraction route")

    bias = int(extract(r"(?m)^#define IA64_FP_WRE_BIAS\s+(0x[0-9a-f]+)$",
                       fp, "input exponent bias")[1], 16)
    extract(r"product_sign=left\.sign\^right\.sign"
            r"\^\(op==IA64_FP_NEG_MULADD\);", muladd, "product sign")
    extract(r"addend_sign=addend\.sign\^\(op==IA64_FP_MULSUB\);",
            muladd, "addend sign")
    extract(r"if\(addend\.mant==0\)\{ia64_fp_wide_to_raw\(product,product_exp,"
            r"product_sign,false,raw\);returntrue;\}", muladd, "zero-addend route")
    extract(r"uint32_tnormalize=ia64_fp_wide_clz\(&value\);"
            r"value=ia64_fp_wide_shift_left\(value,normalize\);"
            r"raw->sign=sign;raw->exp=exp-normalize;", body(fp, "ia64_fp_wide_to_raw"),
            "raw normalization")
    extract(r"^uint64_tword;word=value->high>>64;if\(word!=0\)"
            r"\{returnclz64\(word\);\}", body(fp, "ia64_fp_wide_clz"),
            "leading-word normalization")
    extract(r"^IA64FPWideresult=\{0\};if\(shift==0\)\{returnvalue;\}",
            body(fp, "ia64_fp_wide_shift_left"), "zero normalization shift")
    extract(
        r"magnitude_compare=product_exp!=addend\.exp"
        r"\?\(product_exp>addend\.exp\?1:-1\):"
        r"ia64_fp_wide_compare\(&product,&addend_value\);"
        r"if\(magnitude_compare==0\)\{raw->sign="
        r"\(\(ia64_fpsr_sf_controls\(env,sf\)>>4\)&3\)==1;returntrue;\}",
        muladd, "exact cancellation route")
    extract(r"^if\(left->high!=right->high\)"
            r"\{returnleft->high>right->high\?1:-1;\}"
            r"if\(left->low!=right->low\)"
            r"\{returnleft->low>right->low\?1:-1;\}return0;$",
            body(fp, "ia64_fp_wide_compare"), "wide comparison equality")
    extract(r"^IA64FPSWARawResultraw=\{0\};if\(!ia64_fp_static_muladd_raw"
            r"\(env,addend,left,right,sf,op,&raw\)\)\{returnfalse;\}"
            r"returnia64_fp_deliver_raw\(env,r1,&raw,sf,precision\);$",
            body(fp, "ia64_fp_try_raw_muladd"), "initialized raw result and delivery")
    extract(r"if\(raw\.mant==0\)\{ia64_fr_write_ext"
            r"\(env,r1,raw\.sign,0,0\);returntrue;\}",
            body(fp, "ia64_fp_deliver_raw"), "signed zero delivery")
    models = f"""
namespace IA64.Floating.FiniteAccumulator

def sourceProduct (a b : BitVec 64) : BitVec 128 :=
  a.zeroExtend 128 * b.zeroExtend 128

def sourceProductPlacement (product : BitVec 128) (exp : BitVec 32) :
    BitVec 256 × BitVec 32 :=
  let large := product >>> {top} != 0
  ((if large then product else product <<< {shift}) ++ (0 : BitVec 128),
   exp + if large then 1 else 0)

def sourceAddendPlacement (mantissa : BitVec 64) : BitVec 256 :=
  (mantissa.zeroExtend 128 <<< {addend}) ++ (0 : BitVec 128)

def sourceAlign (hi lo : BitVec 128) (shift : BitVec 32) : BitVec 256 × Bool :=
  let amt := shift.zeroExtend 128
  let upper := if shift == 0 then hi else if shift < {mid} then hi >>> amt else 0
  let lower :=
    if shift == 0 then lo
    else if shift < {mid} then (hi <<< ({cross} - amt)) ||| (lo >>> amt)
    else if shift == {exact} then hi
    else if shift < {max_width} then hi >>> (shift - {high}).zeroExtend 128
    else 0
  let sticky :=
    if shift == 0 then false
    else if shift < {mid} then (lo &&& (((1 : BitVec 128) <<< amt) - 1)) != 0
    else if shift == {exact} then lo != 0
    else if shift < {max_width} then
      lo != 0 || (hi &&& (((1 : BitVec 128) <<< (shift - {high}).zeroExtend 128) - 1)) != 0
    else !(hi == 0 && lo == 0)
  (upper ++ lower, sticky)

def sourceWideAdd (aHi aLo bHi bLo : BitVec 128) : BitVec 256 × Bool :=
  let low := aLo + bLo
  let high := aHi + bHi
  let resultHigh := high + if low < aLo then 1 else 0
  (resultHigh ++ low, high < aHi || resultHigh < high)

def sourceWideSub (aHi aLo bHi bLo : BitVec 128) : BitVec 256 :=
  (aHi - bHi - if aLo < bLo then 1 else 0) ++ (aLo - bLo)

def sourceWideDecrement (hi lo : BitVec 128) : BitVec 256 :=
  (hi - if lo == 0 then 1 else 0) ++ (lo - 1)

def sourceExtractNormalized (hi lo : BitVec 128) (tail : Bool) :
    BitVec 64 × BitVec 64 × Bool :=
  ((hi >>> {mantissa_shift}).truncate 64, hi.truncate 64, lo != 0 || tail)

def sourceBias : BitVec 32 := {bias}

def sourcePreliminaryExponent (a b : BitVec 32) : BitVec 32 :=
  a + b - sourceBias

def sourceProductSign (a b negateProduct : Bool) : Bool := (a ^^ b) ^^ negateProduct

def sourceCancellationTest (p q : BitVec 256) (pExp qExp : BitVec 32) : Bool :=
  pExp == qExp && (p >>> 128 == q >>> 128) && (p.truncate 128 == q.truncate 128)

def sourceDeliverExactZero (mode : BitVec 2) : Bool × FiniteRounding.Delivery :=
  (mode == 1, (0, 0, 0, false))

end IA64.Floating.FiniteAccumulator
"""
    return models + "".join((HERE / name).read_text(encoding="utf-8")
                            for name in ("FiniteAccumulator.lean.inc", "FusedSpecialCases.lean.inc"))
