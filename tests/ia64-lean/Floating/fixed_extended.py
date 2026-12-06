# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the F11 fixed-integer conversion helper and its TCG call operands."""

import re


def generate_fixed_extended(fp, fpgen, helper, fpreg_header, host_tools, helpers,
                            translate, opcodes, body, macro, get_match):
    get_match(r"^IA64_OPCODE\(FCVT_XF,\s*FP,\s*false,\s*UNKNOWN\)",
              opcodes, "F11 decoder selects the FP generator")
    get_match(re.escape("caseIA64_GENERATOR_FP:returnia64_gen_fp(ctx,insn);"),
              body(translate, "ia64_gen_dispatch"), "F11 native FP dispatch")
    case = get_match(
        r"caseIA64_OP_FCVT_XF:gen_helper_fcvt_xf\(tcg_env,"
        r"tcg_constant_i32\(op->(destination|source1)\),"
        r"tcg_constant_i32\(op->(destination|source1)\)\);break;",
        body(fpgen, "ia64_gen_fp"), "F11 helper operand order",
    )
    get_match(re.escape("DEF_HELPER_3(fcvt_xf,void,env,i32,i32)"),
              re.sub(r"\s+", "", helpers), "F11 TCG helper signature")
    get_match(re.escape("ia64_fp_fcvt_xf(arg0,arg1,arg2);"), body(helper, "helper_fcvt_xf"),
              "F11 wrapper forwards environment and register operands", full=True)
    convert = body(fp, "ia64_fp_fcvt_xf")
    get_match(re.escape(
        "uint64_tvalue;uint64_tmagnitude;uint32_tshift;boolsign;"
        "if(ia64_fr_nat_get(env,r2)){ia64_fr_write_nat(env,r1);return;}"
        "value=ia64_fr_significand(env,r2);"
        "if(value==0){ia64_fr_write_ext(env,r1,false,0,0);return;}"
        "sign=(int64_t)value<0;magnitude=sign?-value:value;shift=clz64(magnitude);"
        "ia64_fr_write_ext(env,r1,sign,IA64_FP_REG_INTEGER_EXP-shift,magnitude<<shift);"
    ), convert, "F11 signed conversion and register write", full=True)
    get_match(re.escape(
        "if(unlikely(env->fp.transaction.active)){ia64_fp_backup_fr(env,reg);}"
        "ia64_fpreg_from_spill(env,reg,mant,(exp&0x1ffff)|((uint64_t)sign<<17));"
    ), body(fp, "ia64_fr_write_ext"), "F11 extended result packing and cache update", full=True)
    zero = get_match(r"returnval\?__builtin_clzll\(val\):(\d+);",
                     body(host_tools, "clz64"), "CLZ on an unsigned 64-bit word", full=True)[1]
    integer_exp = int(macro(fpreg_header, "IA64_FP_REG_INTEGER_EXP").strip(), 0)
    left, right = case.groups()
    return f"""
namespace IA64.Floating

def cLeadingZeros (value : Word) : Nat :=
  if value = 0 then {int(zero)} else 63 - value.toNat.log2

def cFixedExtended (input : Word) : Register :=
  if input = 0 then 0 else
    let negative := input.msb
    let magnitude := if negative then -input else input
    let shift := cLeadingZeros magnitude
    BitVec.ofBool negative ++ BitVec.ofNat 17 ({integer_exp} - shift) ++ (magnitude <<< shift)

def cFixedExtendedHelperArgs (destination source1 : BitVec 7) : BitVec 7 × BitVec 7 :=
  ({left}, {right})

end IA64.Floating
"""
