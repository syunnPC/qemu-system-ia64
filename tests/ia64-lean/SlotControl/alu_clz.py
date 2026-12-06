# SPDX-License-Identifier: GPL-2.0-or-later
"""Read the I9 leading-zero count and its model-gated native TCG path."""

import re

from HelperEmitters import check as wrappers
from Integer import check as c
from SlotControl import check
from SlotControl.reify import recognize


def generate_clz(root):
    target = "target/ia64/translate/"
    source = check.load(root, target + "gen-integer.c")
    translator = check.load(root, target + "translate.c")
    recognize(translator, "ia64_decode_insn_for_model", """
        Ia64Instruction insn = ia64_decode_insn(unit, raw, address, slot);
        return insn;
    """)
    write = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_write"))[0][2])
    nat = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_nat"))[0][2])
    dispatch = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    opcodes = check.load(root, "target/ia64/decode/opcode.inc")
    zero = re.fullmatch(
        r"tcg_gen_clzi_i64\(cpu_gr\[op->destination\],ia64_gr_src\(op->source2\),(\d+)\);break;",
        c.compact(write["CLZ"]),
    )
    c.require(zero is not None and
              c.compact(nat["CLZ"]) == "ia64_gen_integer_nat_from_1(insn,op->destination,op->source2);break;"
              and c.compact(dispatch["CLZ"]) ==
              "ia64_gen_native_integer_write(insn);ia64_gen_native_integer_nat(insn);break;"
              and re.search(r"^IA64_OPCODE\(CLZ, INTEGER, true, SOURCE_R3\)$", opcodes, re.M)
              and "CLZ" not in c.fast_sections(translator)[2], "Changed CLZ writer or NaT path")
    feature = c.compact(c.function(translator, "ia64_insn_required_integer_feature"))
    c.require("caseIA64_OP_CLZ:returnIA64_CPUID4_CZ;" in feature, "Changed CLZ feature selector")
    prepare = c.compact(c.function(translator, "ia64_gen_prepare_insn"))
    c.require(c.compact("""
        required_feature = ia64_insn_required_integer_feature(insn);
        if (required_feature != 0 && !(ia64_env_cpu_class(ctx->env)->cpuid_features & required_feature)) {
            ia64_gen_raise_exception(IA64_EXCP_ILLEGAL, insn->address, insn->raw, insn->slot);
            if (skip == NULL) { return IA64_PREPARE_NORETURN; }
            ia64_gen_predicate_end(skip);
            return IA64_PREPARE_COMPLETE;
        }
    """) in prepare, "Changed feature fault lowering or branch continuation")
    tcg = check.load(root, "tcg/tcg-op.c")
    c.require(c.compact(c.function(tcg, "tcg_gen_clzi_i64")) ==
              "tcg_gen_clz_i64(ret,arg1,tcg_constant_i64(arg2));"
              and c.compact(c.function(tcg, "tcg_gen_clz_i64")) ==
              "if(tcg_op_supported(INDEX_op_clz,TCG_TYPE_I64,0)){"
              "tcg_gen_op3_i64(INDEX_op_clz,ret,arg1,arg2);}else{gen_helper_clz_i64(ret,arg1,arg2);}",
              "Changed generic CLZ immediate or helper lowering")
    header = check.load(root, "target/ia64/cpu.h")
    fault = re.search(r"\bIA64_EXCP_ILLEGAL\s*=\s*(\d+)\b", header)
    runtime = check.load(root, "accel/tcg/tcg-runtime.h")
    helper = re.search(r"^DEF_HELPER_FLAGS_2\(clz_i64, TCG_CALL_NO_RWG_SE, i64, i64, i64\)$", runtime, re.M)
    c.require(helper is not None and fault is not None, "Missing CLZ or illegal-operation declaration")
    decls = {"clz_i64": ("i64", ["i64", "i64"], wrappers.FLAGS["TCG_CALL_NO_RWG_SE"])}
    compiled = wrappers.ast_projection(decls, helper[0], root)
    layouts = wrappers.call_layouts(root)
    cases = []
    for host in wrappers.HOSTS:
        wrapper = compiled[host, "wrappers"]["clz_i64"]
        meta = compiled[host, "metadata"]["clz_i64"]
        cases.append(f"  | .{host} => {wrappers.wrapper_term(wrapper, meta, layouts[wrapper.call_arity])}")
    rows = "\n".join(cases)
    return f"""
namespace IA64Alu

def cLeadingZeroWrapper : IA64HelperEmitters.Host → IA64HelperEmitters.Wrapper
{rows}

def cLeadingZeroOps (cap : Bool) (dst src : ValueArgument) : List IrValueInsn :=
  let operands := [dst, src, .constant {zero[1]}]
  if cap then [⟨.clz, operands⟩] else [⟨.clzCall, operands⟩]

def cUnsupportedClz (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot) : List AluSlotOp :=
  cUnavailableFeature s o d {fault[1]}

end IA64Alu
"""
