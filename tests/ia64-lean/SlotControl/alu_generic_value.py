# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the generic i64 arithmetic wrapper paths selected by A1–A5."""

import re

from Integer import check as c


def validate_publication(source):
    for count, immediate in ((2, 0), (3, 0), (4, 2), (5, 2), (6, 1)):
        name = f"tcg_gen_op{count}"
        arguments = [f"a{i}" for i in range(1, count + 1)]
        fields = "".join(f"op->args[{i}]={arg};" for i, arg in enumerate(arguments))
        expected = f"TCGOp*op=tcg_emit_op(opc,{count});TCGOP_TYPE(op)=type;{fields}returnop;"
        c.require(c.compact(c.function(source, name)) == expected,
                  f"Unsupported generic IR node construction in {name}")
        wrapped = ",".join([f"tcgv_i64_arg({arg})" if i < count - immediate else arg
                            for i, arg in enumerate(arguments)])
        prefix = "return" if count == 4 else ""
        wrapper_name = name + "i" * immediate + "_i64"
        c.require(c.compact(c.function(source, wrapper_name)) ==
                  f"{prefix}{name}(opc,TCG_TYPE_I64,{wrapped});",
                  f"Unsupported generic i64 operation publication in {wrapper_name}")


def generate_wrappers(root):
    source = c.stripped((root / "tcg/tcg-op.c").read_text(encoding="utf-8"))
    validate_publication(source)
    builder = c.stripped((root / "tcg/tcg.c").read_text(encoding="utf-8"))
    c.require(c.compact(c.function(builder, "tcg_emit_op")) ==
              "TCGOp*op=tcg_op_alloc(opc,nargs);if(tcg_ctx->emit_before_op){"
              "QTAILQ_INSERT_BEFORE(tcg_ctx->emit_before_op,op,link);}else{"
              "QTAILQ_INSERT_TAIL(&tcg_ctx->ops,op,link);}returnop;",
              "Unsupported generic IR placement")
    allocation = c.compact(c.function(builder, "tcg_op_alloc"))
    c.require(allocation.endswith("found:memset(op,0,offsetof(TCGOp,link));op->opc=opc;"
                                 "op->nargs=nargs;tcg_debug_assert(op->nargs==nargs);"
                                 "s->nb_ops++;returnop;"),
              "Unsupported opcode initialization")

    def require(name, expected):
        actual = c.compact(c.function(source, f"tcg_gen_{name}_i64"))
        c.require(actual == expected, f"Unsupported A1–A5 generic wrapper {name}")

    direct = {}
    for name in ("add", "sub", "and", "or", "xor", "shl", "shr"):
        actual = c.compact(c.function(source, f"tcg_gen_{name}_i64"))
        match = re.fullmatch(r"tcg_gen_op3_i64\(INDEX_op_(\w+),(ret|arg1|arg2),"
                             r"(ret|arg1|arg2),(ret|arg1|arg2)\);", actual)
        c.require(match is not None, f"Unsupported A1–A5 binary emitter {name}")
        opcode, *arguments = match.groups()
        names = {"ret": "out", "arg1": "a", "arg2": "b"}
        direct[name] = f"emit .{opcode} [{', '.join(names[arg] for arg in arguments)}]"

    require("mov", "if(ret!=arg){tcg_gen_op2_i64(INDEX_op_mov,ret,arg);}")
    require("movi", "tcg_gen_mov_i64(ret,tcg_constant_i64(arg));")
    for kind in ("add", "shl", "shr"):
        assertion = "" if kind == "add" else "tcg_debug_assert(arg2>=0&&arg2<64);"
        require(kind + "i", assertion + "if(arg2==0){tcg_gen_mov_i64(ret,arg1);}"
                f"else{{tcg_gen_{kind}_i64(ret,arg1,tcg_constant_i64(arg2));}}")
    require("subi", "tcg_gen_addi_i64(ret,arg1,-arg2);")
    require("ori", "if(arg2==-1){tcg_gen_movi_i64(ret,-1);}elseif(arg2==0){"
            "tcg_gen_mov_i64(ret,arg1);}else{tcg_gen_or_i64(ret,arg1,tcg_constant_i64(arg2));}")
    require("xori", "if(arg2==0){tcg_gen_mov_i64(ret,arg1);}elseif(arg2==-1&&"
            "tcg_op_supported(INDEX_op_not,TCG_TYPE_I64,0)){tcg_gen_op2_i64(INDEX_op_not,ret,arg1);}"
            "else{tcg_gen_xor_i64(ret,arg1,tcg_constant_i64(arg2));}")
    require("not", "if(tcg_op_supported(INDEX_op_not,TCG_TYPE_I64,0)){"
            "tcg_gen_op2_i64(INDEX_op_not,ret,arg);}else{tcg_gen_xori_i64(ret,arg,-1);}")
    require("andi", "switch(arg2){case0:tcg_gen_movi_i64(ret,0);return;"
            "case-1:tcg_gen_mov_i64(ret,arg1);return;default:if(!(arg2&(arg2+1))){"
            "unsignedlen=ctz64(~arg2);if(TCG_TARGET_extract_valid(TCG_TYPE_I64,0,len)){"
            "tcg_gen_extract_i64(ret,arg1,0,len);return;}}break;}"
            "tcg_gen_and_i64(ret,arg1,tcg_constant_i64(arg2));")
    require("ext32u", "tcg_gen_extract_i64(ret,arg,0,32);")
    require("extract", "uint64_tmask;tcg_debug_assert(ofs<64);tcg_debug_assert(len>0);"
            "tcg_debug_assert(len<=64);tcg_debug_assert(ofs+len<=64);"
            "if(ofs+len==64){tcg_gen_shri_i64(ret,arg,64-len);return;}"
            "if(TCG_TARGET_extract_valid(TCG_TYPE_I64,ofs,len)){"
            "tcg_gen_op4ii_i64(INDEX_op_extract,ret,arg,ofs,len);return;}"
            "mask=(1ull<<len)-1;if(ofs==0){tcg_gen_andi_i64(ret,arg,mask);return;}"
            "if(TCG_TARGET_extract_valid(TCG_TYPE_I64,0,ofs+len)){"
            "tcg_gen_op4ii_i64(INDEX_op_extract,ret,arg,0,ofs+len);tcg_gen_shri_i64(ret,ret,ofs);return;}"
            "if(tcg_op_imm_match(INDEX_op_and,TCG_TYPE_I64,mask)){"
            "tcg_gen_shri_i64(ret,arg,ofs);tcg_gen_andi_i64(ret,ret,mask);}"
            "else{tcg_gen_shli_i64(ret,arg,64-len-ofs);tcg_gen_shri_i64(ret,ret,64-len);}")
    require("deposit", "tcg_debug_assert(ofs<64);tcg_debug_assert(len>0);"
            "tcg_debug_assert(len<=64);tcg_debug_assert(ofs+len<=64);"
            "if(len==64){tcg_gen_mov_i64(ret,arg2);}else{"
            "tcg_gen_op5ii_i64(INDEX_op_deposit,ret,arg1,arg2,ofs,len);}")
    require("movcond", "if(cond==TCG_COND_ALWAYS){tcg_gen_mov_i64(ret,v1);}"
            "elseif(cond==TCG_COND_NEVER){tcg_gen_mov_i64(ret,v2);}"
            "else{tcg_gen_op6i_i64(INDEX_op_movcond,ret,c1,c2,v1,v2,cond);}")

    direct_defs = '\n'.join(
        f"private def gen_{name} (out a b : ValueArgument) := {expression}"
        for name, expression in direct.items()
    )
    return f"""
namespace IA64Alu

private def emit (code : IrValueOpcode) (args : List ValueArgument) : List IrValueInsn := [⟨code, args⟩]
private def genMove (out input : ValueArgument) :=
  if out ≠ input then emit .mov [out, input] else []

{direct_defs}

private def genAddi (out a : ValueArgument) (word : BitVec 64) :=
  if word = 0 then genMove out a else gen_add out a (.constant word)

private def genXori (caps : ValueCapabilities) (out a : ValueArgument) (word : BitVec 64) :=
  if word = 0 then genMove out a
  else if word = -1 && caps.supportsNot then emit .not [out, a]
  else gen_xor out a (.constant word)

private def extractLow (out a : ValueArgument) (len : Nat) :=
  emit .extract [out, a, .immediate 0, .immediate (BitVec.ofNat 64 len)]

def cIrValue (caps : ValueCapabilities) : ValueOp × List ValueArgument → List IrValueInsn
  | (.add, [out, a, b]) => gen_add out a b
  | (.sub, [out, a, b]) => gen_sub out a b
  | (.and, [out, a, b]) => gen_and out a b
  | (.or, [out, a, b]) => gen_or out a b
  | (.xor, [out, a, b]) => gen_xor out a b
  | (.movi, [out, .immediate word]) => genMove out (.constant word)
  | (.addi, [out, a, .immediate word]) => genAddi out a word
  | (.subi, [out, a, .immediate word]) => genAddi out a (-word)
  | (.shli, [out, a, .immediate word]) =>
    if word = 0 then genMove out a else gen_shl out a (.constant word)
  | (.shri, [out, a, .immediate word]) =>
    if word = 0 then genMove out a else gen_shr out a (.constant word)
  | (.andi, [out, a, .immediate word]) =>
    if word = 0 then genMove out (.constant 0)
    else if word = -1 then genMove out a
    else if ((word &&& (word + 1)) == 0) && caps.supportsLowExtract (firstUnset word) then
      extractLow out a (firstUnset word)
    else gen_and out a (.constant word)
  | (.ori, [out, a, .immediate word]) =>
    if word = -1 then genMove out (.constant (-1))
    else if word = 0 then genMove out a else gen_or out a (.constant word)
  | (.xori, [out, a, .immediate word]) => genXori caps out a word
  | (.not, [out, a]) =>
    if caps.supportsNot then emit .not [out, a] else genXori caps out a (-1)
  | (.ext32u, [out, a]) =>
    if caps.supportsLowExtract 32 then extractLow out a 32
    else gen_and out a (.constant ((1 <<< (32 : Nat)) - 1))
  | (.select cond, [out, a, b, x, y]) => emit (.movcond cond) [out, a, b, x, y]
  | (.depositBit, [out, base, bit, .immediate pos]) => emit .deposit [out, base, bit, .immediate pos, .immediate 1]
  | _ => []

end IA64Alu
"""
