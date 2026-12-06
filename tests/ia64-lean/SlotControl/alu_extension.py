# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the I29 sign- and zero-extension generator arms and generic wrappers."""

import re

from Integer import check as c
from SlotControl import check



EXTENSIONS = ("SXT1", "SXT2", "SXT4", "ZXT1", "ZXT2", "ZXT4")


def generate_extension(root):
    source = check.load(root, "target/ia64/translate/gen-integer.c")
    tcg = check.load(root, "tcg/tcg-op.c")
    write = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_write"))[0][2])
    nat = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_nat"))[0][2])
    dispatch = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    opcodes = check.load(root, "target/ia64/decode/opcode.inc")
    translator = check.load(root, "target/ia64/translate/translate.c")
    feature = c.function(translator, "ia64_insn_required_integer_feature")
    c.require(c.compact(feature[feature.index("default:"):]) == "default:return0;}",
              "Changed baseline integer feature default")
    c.require(not set(EXTENSIONS).intersection(re.findall(r"case IA64_OP_(\w+):", feature)),
              "A base extension now uses a CPU model feature gate")
    c.require(not set(EXTENSIONS).intersection(c.fast_sections(translator)[2]),
              "An I29 extension now uses the branchless A-format path")
    for name, body in {
        "tcg_gen_sar_i64": "tcg_gen_op3_i64(INDEX_op_sar,ret,arg1,arg2);",
        "tcg_gen_sari_i64":
            "tcg_debug_assert(arg2>=0&&arg2<64);if(arg2==0){tcg_gen_mov_i64(ret,arg1);}"
            "else{tcg_gen_sar_i64(ret,arg1,tcg_constant_i64(arg2));}",
    }.items():
        c.require(c.compact(c.function(tcg, name)) == body, f"Unexpected extension fallback in {name}")
    signed = c.compact(c.function(tcg, "tcg_gen_sextract_i64"))
    c.require(signed == c.compact("""
        tcg_debug_assert(ofs < 64);
        tcg_debug_assert(len > 0);
        tcg_debug_assert(len <= 64);
        tcg_debug_assert(ofs + len <= 64);
        if (ofs + len == 64) { tcg_gen_sari_i64(ret, arg, 64 - len); return; }
        if (TCG_TARGET_sextract_valid(TCG_TYPE_I64, ofs, len)) {
            tcg_gen_op4ii_i64(INDEX_op_sextract, ret, arg, ofs, len);
            return;
        }
        if (TCG_TARGET_sextract_valid(TCG_TYPE_I64, 0, ofs + len)) {
            tcg_gen_op4ii_i64(INDEX_op_sextract, ret, arg, 0, ofs + len);
            tcg_gen_sari_i64(ret, ret, ofs);
            return;
        }
        if (TCG_TARGET_sextract_valid(TCG_TYPE_I64, 0, len)) {
            tcg_gen_shri_i64(ret, arg, ofs);
            tcg_gen_op4ii_i64(INDEX_op_sextract, ret, ret, 0, len);
            return;
        }
        tcg_gen_shli_i64(ret, arg, 64 - len - ofs);
        tcg_gen_sari_i64(ret, ret, 64 - len);
    """), "Unexpected signed extract emitter")
    arms = []
    for opcode in EXTENSIONS:
        c.require(re.search(rf"^IA64_OPCODE\({opcode}, INTEGER, true, SOURCE_R3\)$", opcodes, re.M),
                  f"Unexpected extension classify/NaT facts in {opcode}")
        c.require(c.compact(nat[opcode]) == "ia64_gen_integer_nat_from_1(insn,op->destination,op->source2);break;"
                  and c.compact(dispatch[opcode]) ==
                  "ia64_gen_native_integer_write(insn);ia64_gen_native_integer_nat(insn);break;",
                  f"Unexpected extension value/NaT schedule in {opcode}")
        emitter = re.fullmatch(r"tcg_gen_(ext(?:8|16|32)[su])_i64\(cpu_gr\[op->destination\],"
                               r"ia64_gr_src\(op->source2\)\);break;", c.compact(write[opcode]))
        c.require(emitter is not None, f"Unexpected integer extension emitter {opcode}")
        wrapper = re.fullmatch(r"tcg_gen_(s?extract)_i64\(ret,arg,0,(8|16|32)\);",
                               c.compact(c.function(tcg, f"tcg_gen_{emitter[1]}_i64")))
        c.require(wrapper is not None, f"Unexpected extension wrapper {emitter[1]}")
        arms.append(f"  | .{opcode} => ⟨{str(wrapper[1] == 'sextract').lower()}, {wrapper[2]}⟩")
    variants = "\n".join(arms)
    return f"""
namespace IA64Alu

def cExtension : ExtensionOpcode → Extension
{variants}

def cExtensionOps (caps : ValueCapabilities) (signedExtract : Nat → Bool)
    (extension : Extension) (ret arg : ValueArgument) : List IrValueInsn :=
  let len := extension.width
  let amount := BitVec.ofNat 64 (64 - len)
  let lenBits := BitVec.ofNat 64 len
  if extension.signed then
    if signedExtract len then [⟨.sextract, [ret, arg, .immediate 0, .immediate lenBits]⟩]
    else [⟨.shl, [ret, arg, .constant amount]⟩, ⟨.sar, [ret, ret, .constant amount]⟩]
  else if caps.supportsLowExtract len then
    [⟨.extract, [ret, arg, .immediate 0, .immediate lenBits]⟩]
  else [⟨.and, [ret, arg, .constant (BitVec.ofNat 64 ((1 <<< len) - 1))]⟩]

end IA64Alu
"""
