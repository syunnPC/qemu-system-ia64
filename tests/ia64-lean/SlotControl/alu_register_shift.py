# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the source register-count shift generators to generic TCG IR."""

import re

from Integer import check as c
from SlotControl import check


REGISTER_SHIFTS = ("SHL", "SHRU", "SHR")


def generate_register_shift(root):
    source = check.load(root, "target/ia64/translate/gen-integer.c")
    write = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_write"))[0][2])
    nat = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_nat"))[0][2])
    dispatch = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    opcodes = check.load(root, "target/ia64/decode/opcode.inc")
    translator = check.load(root, "target/ia64/translate/translate.c")
    feature = c.function(translator, "ia64_insn_required_integer_feature")
    c.require(c.compact(feature[feature.index("default:"):]) == "default:return0;}",
              "Changed baseline integer feature default")
    c.require(not set(REGISTER_SHIFTS).intersection(re.findall(r"case IA64_OP_(\w+):", feature)),
              "A base shift now uses a CPU model feature gate")
    c.require(not set(REGISTER_SHIFTS).intersection(c.fast_sections(translator)[2]),
              "A register-count shift now uses the branchless A-format path")
    c.require(c.compact(c.function(check.load(root, "tcg/tcg-op.c"), "tcg_gen_sar_i64")) ==
              "tcg_gen_op3_i64(INDEX_op_sar,ret,arg1,arg2);", "Unexpected generic SAR emitter")
    rows = []
    for opcode in REGISTER_SHIFTS:
        c.require(re.search(rf"^IA64_OPCODE\({opcode}, INTEGER, true, SOURCES_R2_R3\)$", opcodes, re.M),
                  f"Unexpected {opcode} writer or known NaT policy")
        c.require(c.compact(nat[opcode]) ==
                  "ia64_gen_integer_nat_from_2(insn,op->destination,op->source1,op->source2);break;"
                  and c.compact(dispatch[opcode]) ==
                  "ia64_gen_native_integer_write(insn);ia64_gen_native_integer_nat(insn);break;",
                  f"Unexpected {opcode} NaT operands or generator order")
        value = c.compact(write[opcode])
        clipped = re.fullmatch(
            r"tmp=tcg_temp_new_i64\(\);"
            r"tcg_gen_andi_i64\(tmp,ia64_gr_src\(op->source1\),(0x[\da-f]+|\d+)\);"
            r"TCGv_i64(\w+)=tcg_temp_new_i64\(\);"
            r"tcg_gen_(shl|shr)_i64\(\2,ia64_gr_src\(op->source2\),tmp\);"
            r"tcg_gen_movcond_i64\(TCG_COND_(GTU|GEU),cpu_gr\[op->destination\],"
            r"ia64_gr_src\(op->source1\),tcg_constant_i64\((\d+)\),"
            r"tcg_constant_i64\((\d+)\),\2\);break;", value,
        )
        clamp = re.fullmatch(
            r"tmp=tcg_temp_new_i64\(\);"
            r"tcg_gen_movcond_i64\(TCG_COND_(GTU|GEU),tmp,ia64_gr_src\(op->source1\),"
            r"tcg_constant_i64\((\d+)\),tcg_constant_i64\((\d+)\),"
            r"ia64_gr_src\(op->source1\)\);"
            r"tcg_gen_sar_i64\(cpu_gr\[op->destination\],ia64_gr_src\(op->source2\),tmp\);break;", value,
        )
        c.require(bool(clipped) != bool(clamp), f"Unsupported {opcode} register-count schedule")
        if clipped:
            mask, _, shift, cond, bound, overflow = clipped.groups()
            schedule = f".checkedResult .{shift} .{cond.lower()} {int(mask, 0)} {bound} {overflow}"
        else:
            cond, bound, saturate = clamp.groups()
            schedule = f".clampedCount .{cond.lower()} {bound} {saturate}"
        rows.append(f"  | .{opcode} => {schedule}")
    variants = "\n".join(rows)
    return f"""
namespace IA64Alu

def cRegisterShift : RegisterShiftOpcode → RegisterShiftProgram
{variants}

def cRegisterShiftOps (p : RegisterShiftProgram) (caps : ValueCapabilities)
    (dst count input : ValueArgument) : List IrValueInsn :=
  match p with
  | .checkedResult operation cond mask bound overflow =>
    let amount := ValueArgument.temporary 0
    let result := ValueArgument.temporary 1
    cIrValue caps (.andi, [amount, count, .immediate mask]) ++
      [⟨operation, [result, input, amount]⟩,
       ⟨.movcond cond, [dst, count, .constant bound, .constant overflow, result]⟩]
  | .clampedCount cond bound maximum =>
    let clamped := ValueArgument.temporary 0
    [⟨.movcond cond, [clamped, count, .constant bound, .constant maximum, count]⟩,
     ⟨.sar, [dst, input, clamped]⟩]

end IA64Alu
"""
