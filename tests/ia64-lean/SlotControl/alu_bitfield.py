# SPDX-License-Identifier: GPL-2.0-or-later
"""Normalize native scalar bitfield generators and shift-right-pair."""

import re

from Integer import check as c
from SlotControl import check


BITFIELDS = ("SHRP_IMM", "EXTR", "EXTRU", "DEPZ", "DEPZ_IMM", "DEP")


VALUES = {
    "SHRP_IMM": """
        if ((op->immediate & 0x3f) == 0) {
            tcg_gen_mov_i64(cpu_gr[op->destination], ia64_gr_src(op->source2));
        } else {
            tmp = tcg_temp_new_i64();
            tmp2 = tcg_temp_new_i64();
            tcg_gen_shri_i64(tmp, ia64_gr_src(op->source2), op->immediate & 0x3f);
            tcg_gen_shli_i64(tmp2, ia64_gr_src(op->source1), 64 - (op->immediate & 0x3f));
            tcg_gen_or_i64(cpu_gr[op->destination], tmp, tmp2);
        }
        break;
    """,
    "EXTR": """{
        TCGv_i64 pos = tcg_temp_new_i64();
        TCGv_i64 len_tcg = tcg_temp_new_i64();
        TCGv_i64 val = tcg_temp_new_i64();
        TCGv_i64 sign_bit = tcg_temp_new_i64();
        const uint64_t pos_imm = op->immediate & 0x3f;
        const uint64_t len_imm = ia64_bitfield_effective_len(pos_imm, op->immediate >> 6);
        tmp = tcg_temp_new_i64();
        tcg_gen_movi_i64(pos, pos_imm);
        tcg_gen_movi_i64(len_tcg, len_imm);
        tcg_gen_shr_i64(val, ia64_gr_src(op->source2), pos);
        tcg_gen_movi_i64(tmp, ia64_low_mask(len_imm));
        tcg_gen_and_i64(val, val, tmp);
        tcg_gen_subi_i64(len_tcg, len_tcg, 1);
        tcg_gen_movi_i64(sign_bit, 1);
        tcg_gen_shl_i64(sign_bit, sign_bit, len_tcg);
        tcg_gen_xor_i64(val, val, sign_bit);
        tcg_gen_sub_i64(cpu_gr[op->destination], val, sign_bit);
        break;
    }""",
    "EXTRU": """{
        const uint64_t pos = op->immediate & 0x3f;
        const uint64_t len = ia64_bitfield_effective_len(pos, op->immediate >> 6);
        tmp = tcg_temp_new_i64();
        tmp2 = tcg_temp_new_i64();
        tcg_gen_movi_i64(tmp, ia64_low_mask(len));
        tcg_gen_shri_i64(tmp2, ia64_gr_src(op->source2), pos);
        tcg_gen_and_i64(cpu_gr[op->destination], tmp2, tmp);
        break;
    }""",
    "DEPZ": """{
        const uint64_t pos = op->immediate & 0x3f;
        const uint64_t len = (op->immediate >> 6) & 0x7f;
        tmp = tcg_temp_new_i64();
        tmp2 = tcg_temp_new_i64();
        tcg_gen_movi_i64(tmp, ia64_deposit_mask(pos, len));
        tcg_gen_shli_i64(tmp2, ia64_gr_src(op->source1), pos);
        tcg_gen_and_i64(cpu_gr[op->destination], tmp2, tmp);
        break;
    }""",
    "DEPZ_IMM": """{
        const uint64_t pos = op->immediate & 0x3f;
        const uint64_t len = (op->immediate >> 6) & 0x7f;
        const int64_t src = (int8_t)((op->immediate >> 13) & 0xff);
        uint64_t mask_value = ia64_deposit_mask(pos, len);
        tcg_gen_movi_i64(cpu_gr[op->destination], (((uint64_t)src << pos) & mask_value));
        break;
    }""",
    "DEP": """{
        TCGv_i64 mask = tcg_temp_new_i64();
        TCGv_i64 pos = tcg_temp_new_i64();
        TCGv_i64 len = tcg_temp_new_i64();
        TCGv_i64 base = tcg_temp_new_i64();
        TCGv_i64 shifted = tcg_temp_new_i64();
        tcg_gen_movi_i64(pos, op->immediate & 0x3f);
        tcg_gen_movi_i64(len, (op->immediate >> 6) & 0x3f);
        tcg_gen_movi_i64(mask, 1);
        tcg_gen_shl_i64(mask, mask, len);
        tcg_gen_subi_i64(mask, mask, 1);
        tcg_gen_shl_i64(mask, mask, pos);
        tcg_gen_not_i64(mask, mask);
        tcg_gen_and_i64(base, ia64_gr_src(op->source2), mask);
        tcg_gen_not_i64(mask, mask);
        tcg_gen_shl_i64(shifted, ia64_gr_src(op->source1), pos);
        tcg_gen_and_i64(shifted, shifted, mask);
        tcg_gen_or_i64(cpu_gr[op->destination], base, shifted);
        break;
    }""",
}


def generate_bitfield(root):
    source = check.load(root, "target/ia64/translate/gen-integer.c")
    write = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_write"))[0][2])
    nat = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_nat"))[0][2])
    dispatch = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    opcodes = check.load(root, "target/ia64/decode/opcode.inc")
    translator = check.load(root, "target/ia64/translate/translate.c")
    feature = c.function(translator, "ia64_insn_required_integer_feature")
    c.require(c.compact(feature[feature.index("default:"):]) == "default:return0;}"
              and not set(BITFIELDS).intersection(re.findall(r"case IA64_OP_(\w+):", feature)),
              "A baseline I-format bitfield now uses a CPU model gate")
    c.require(not set(BITFIELDS).intersection(c.fast_sections(translator)[2]),
              "A bitfield now uses the branchless A-format path")
    for name in BITFIELDS:
        c.require(c.compact(write[name]) == c.compact(VALUES[name]), f"Changed exact value schedule in {name}")
        c.require(c.compact(dispatch[name]) ==
                  "ia64_gen_native_integer_write(insn);ia64_gen_native_integer_nat(insn);break;",
                  f"Changed value/NaT order in {name}")
        if name == "DEPZ_IMM":
            recipe = "CLEAR"
            expected = "ia64_gen_gr_nat_clear(insn,op->destination);break;"
        elif name in ("DEP", "SHRP_IMM"):
            recipe = "SOURCES_R2_R3"
            expected = "ia64_gen_integer_nat_from_2(insn,op->destination,op->source1,op->source2);break;"
        else:
            left = name == "DEPZ"
            recipe = "SOURCE_R2" if left else "SOURCE_R3"
            expected = f"ia64_gen_integer_nat_from_1(insn,op->destination,op->source{1 if left else 2});break;"
        c.require(c.compact(nat[name]) == expected
                  and re.search(rf"^IA64_OPCODE\({name}, INTEGER, true, {recipe}\)$", opcodes, re.M),
                  f"Changed {name} source NaT policy")
    return lift_native_bitfield_values()


def lift_native_bitfield_values():
    return """
namespace IA64Alu

open IA64Integer (sourceLowMask sourceEffectiveLen sourceDepositMask)

private def cEmitBinary (opcode : IrValueOpcode) (out a b : ValueArgument) : List IrValueInsn :=
  [⟨opcode, [out, a, b]⟩]

private def cGenImm (caps : ValueCapabilities) (opcode : ValueOp)
    (out src : ValueArgument) (imm : BitVec 64) : List IrValueInsn :=
  cIrValue caps (opcode, [out, src, .immediate imm])

private def cMoveImm (caps : ValueCapabilities) (out : ValueArgument) (value : BitVec 64) :
    List IrValueInsn := cIrValue caps (.movi, [out, .immediate value])

def cBitfieldValue (caps : ValueCapabilities) (tag : BitfieldOpcode)
    (dst a b : ValueArgument) (packed : BitVec 64) : List IrValueInsn :=
  let pos := packed &&& 63#64
  let len := packed >>> (6 : Nat)
  let t0 := ValueArgument.temporary 0
  let t1 := ValueArgument.temporary 1
  let t2 := ValueArgument.temporary 2
  let t3 := ValueArgument.temporary 3
  let t4 := ValueArgument.temporary 4
  match tag with
  | .SHRP_IMM =>
    if pos = 0 then
      if dst ≠ b then [⟨.mov, [dst, b]⟩] else []
    else
      cGenImm caps .shri t0 b pos ++ cGenImm caps .shli t1 a (64 - pos) ++ cEmitBinary .or dst t0 t1
  | .EXTRU =>
    let n := sourceEffectiveLen pos len
    cMoveImm caps t0 (sourceLowMask n) ++ cGenImm caps .shri t1 b pos ++ cEmitBinary .and dst t1 t0
  | .DEPZ =>
    let mask := sourceDepositMask pos (len &&& 127#64)
    cMoveImm caps t0 mask ++ cGenImm caps .shli t1 a pos ++ cEmitBinary .and dst t1 t0
  | .DEPZ_IMM =>
    let src := ((packed >>> (13 : Nat)) &&& 255#64).extractLsb' 0 8
    cMoveImm caps dst ((src.signExtend 64 <<< pos) &&& sourceDepositMask pos (len &&& 127#64))
  | .EXTR =>
    let n := sourceEffectiveLen pos len
    cMoveImm caps t0 pos ++ cMoveImm caps t1 n ++ cEmitBinary .shr t2 b t0 ++
    cMoveImm caps t4 (sourceLowMask n) ++ cEmitBinary .and t2 t2 t4 ++
    cGenImm caps .subi t1 t1 1 ++ cMoveImm caps t3 1 ++ cEmitBinary .shl t3 t3 t1 ++
    cEmitBinary .xor t2 t2 t3 ++ cEmitBinary .sub dst t2 t3
  | .DEP =>
    cMoveImm caps t1 pos ++ cMoveImm caps t2 (len &&& 63#64) ++ cMoveImm caps t0 1 ++
    cEmitBinary .shl t0 t0 t2 ++ cGenImm caps .subi t0 t0 1 ++ cEmitBinary .shl t0 t0 t1 ++
    cIrValue caps (.not, [t0, t0]) ++ cEmitBinary .and t3 b t0 ++ cIrValue caps (.not, [t0, t0]) ++
    cEmitBinary .shl t4 a t1 ++ cEmitBinary .and t4 t4 t0 ++ cEmitBinary .or dst t3 t4

end IA64Alu
"""
