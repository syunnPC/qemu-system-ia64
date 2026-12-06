# SPDX-License-Identifier: GPL-2.0-or-later
"""Read the I9 population-count generator and the common TCG helper wrapper."""

import re

from HelperEmitters import check as wrappers
from Integer import check as c
from SlotControl import check


def generate_popcount(root):
    source = check.load(root, "target/ia64/translate/gen-integer.c")
    write = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_write"))[0][2])
    nat = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_nat"))[0][2])
    dispatch = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    opcodes = check.load(root, "target/ia64/decode/opcode.inc")
    translator = check.load(root, "target/ia64/translate/translate.c")
    feature = c.function(translator, "ia64_insn_required_integer_feature")
    c.require(c.compact(feature[feature.index("default:"):]) == "default:return0;}"
              and "IA64_OP_POPCNT" not in feature
              and "POPCNT" not in c.fast_sections(translator)[2],
              "Changed baseline population-count dispatch")
    c.require(re.search(r"^IA64_OPCODE\(POPCNT, INTEGER, true, SOURCE_R3\)$", opcodes, re.M)
              and c.compact(write["POPCNT"]) ==
              "tcg_gen_ctpop_i64(cpu_gr[op->destination],ia64_gr_src(op->source2));break;"
              and c.compact(nat["POPCNT"]) ==
              "ia64_gen_integer_nat_from_1(insn,op->destination,op->source2);break;"
              and c.compact(dispatch["POPCNT"]) ==
              "ia64_gen_native_integer_write(insn);ia64_gen_native_integer_nat(insn);break;",
              "Changed population-count value or NaT schedule")
    tcg = check.load(root, "tcg/tcg-op.c")
    c.require(c.compact(c.function(tcg, "tcg_gen_ctpop_i64")) ==
              "if(tcg_op_supported(INDEX_op_ctpop,TCG_TYPE_I64,0)){"
              "tcg_gen_op2_i64(INDEX_op_ctpop,ret,arg1);}else{gen_helper_ctpop_i64(ret,arg1);}",
              "Changed generic population-count capability or fallback")
    runtime = check.load(root, "accel/tcg/tcg-runtime.h")
    helper = re.search(r"^DEF_HELPER_FLAGS_1\(ctpop_i64, TCG_CALL_NO_RWG_SE, i64, i64\)$",
                       runtime, re.M)
    c.require(helper is not None, "Changed pure i64 population-count helper declaration")
    decls = {"ctpop_i64": ("i64", ["i64"], wrappers.FLAGS["TCG_CALL_NO_RWG_SE"])}
    compiled = wrappers.ast_projection(decls, helper[0], root)
    layouts = wrappers.call_layouts(root)
    cases = []
    for host in wrappers.HOSTS:
        wrapper = compiled[host, "wrappers"]["ctpop_i64"]
        meta = compiled[host, "metadata"]["ctpop_i64"]
        cases.append(f"  | .{host} => {wrappers.wrapper_term(wrapper, meta, layouts[wrapper.call_arity])}")
    return """
namespace IA64Alu

def cPopulationWrapper : IA64HelperEmitters.Host → IA64HelperEmitters.Wrapper
""" + "\n".join(cases) + """

def cPopulationOps (cap : Bool) (dst src : ValueArgument) : List IrValueInsn :=
  if cap then [⟨.ctpop, [dst, src]⟩] else [⟨.ctpopCall, [dst, src]⟩]

end IA64Alu
"""
