# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the model-gated MPY4 and MPYSHL4 generic TCG emitters."""

import re

from Integer import check as c
from SlotControl import check


MULTIPLY_WORD = ("MPY4", "MPYSHL4")


def generate_multiply_word(root):
    source = check.load(root, "target/ia64/translate/gen-integer.c")
    translator = check.load(root, "target/ia64/translate/translate.c")
    tcg = check.load(root, "tcg/tcg-op.c")
    c.require(c.compact(c.function(tcg, "tcg_gen_mul_i64")) ==
              "tcg_gen_op3_i64(INDEX_op_mul,ret,arg1,arg2);", "Changed generic multiply emission")
    feature = c.compact(c.function(translator, "ia64_insn_required_integer_feature"))
    c.require("caseIA64_OP_MPY4:caseIA64_OP_MPYSHL4:returnIA64_CPUID4_X2;" in feature
              and not set(MULTIPLY_WORD).intersection(c.fast_sections(translator)[2]),
              "Changed X2 feature or fast dispatch")
    write = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_write"))[0][2])
    nat = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_nat"))[0][2])
    dispatch = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    opcodes = check.load(root, "target/ia64/decode/opcode.inc")
    for tag in MULTIPLY_WORD:
        c.require(re.search(rf"^IA64_OPCODE\({tag}, INTEGER, true, SOURCES_R2_R3\)$", opcodes, re.M)
                  and c.compact(nat[tag]) ==
                  "ia64_gen_integer_nat_from_2(insn,op->destination,op->source1,op->source2);break;"
                  and c.compact(dispatch[tag]) ==
                  "ia64_gen_native_integer_write(insn);ia64_gen_native_integer_nat(insn);break;",
                  f"Changed {tag} scheduling or NaT policy")
    c.require(c.compact(write["MPY4"]) == c.compact("""
        {
            TCGv_i64 tmpr2 = tcg_temp_new_i64();
            TCGv_i64 tmpr3 = tcg_temp_new_i64();
            tcg_gen_ext32u_i64(tmpr2, ia64_gr_src(op->source1));
            tcg_gen_ext32u_i64(tmpr3, ia64_gr_src(op->source2));
            tcg_gen_mul_i64(cpu_gr[op->destination], tmpr2, tmpr3);
            break;
        }
    """), "Changed exact MPY4 value emission")
    shl = re.fullmatch(
        r"\{TCGv_i64tmpr2=tcg_temp_new_i64\(\);TCGv_i64tmpr3=tcg_temp_new_i64\(\);"
        r"TCGv_i64mul_res=tcg_temp_new_i64\(\);"
        r"tcg_gen_shri_i64\(tmpr2,ia64_gr_src\(op->source1\),(\d+)\);"
        r"tcg_gen_ext32u_i64\(tmpr3,ia64_gr_src\(op->source2\)\);"
        r"tcg_gen_mul_i64\(mul_res,tmpr2,tmpr3\);"
        r"tcg_gen_shli_i64\(cpu_gr\[op->destination\],mul_res,(\d+)\);break;\}",
        c.compact(write["MPYSHL4"]),
    )
    c.require(shl is not None, "Changed exact MPYSHL4 value emission")
    header = check.load(root, "target/ia64/cpu.h")
    fault = re.search(r"\bIA64_EXCP_ILLEGAL\s*=\s*(\d+)\b", header)
    c.require(fault is not None, "Missing integer feature fault number")
    return f"""
namespace IA64Alu

def cMultiplyWordOps (tag : MultiplyWordOpcode) (caps : ValueCapabilities)
    (dst left right : ValueArgument) : List IrValueInsn :=
  let t0 := ValueArgument.temporary 0
  let t1 := ValueArgument.temporary 1
  let product := ValueArgument.temporary 2
  match tag with
  | .MPY4 =>
    cIrValue caps (.ext32u, [t0, left]) ++ cIrValue caps (.ext32u, [t1, right]) ++
      [⟨.mul, [dst, t0, t1]⟩]
  | .MPYSHL4 =>
    cIrValue caps (.shri, [t0, left, .immediate {shl[1]}]) ++ cIrValue caps (.ext32u, [t1, right]) ++
      [⟨.mul, [product, t0, t1]⟩] ++ cIrValue caps (.shli, [dst, product, .immediate {shl[2]}])

def cUnsupportedX2 (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot) : List AluSlotOp :=
  cUnavailableFeature s o d {fault[1]}

end IA64Alu
"""
