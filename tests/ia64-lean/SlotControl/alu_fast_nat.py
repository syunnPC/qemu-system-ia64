# SPDX-License-Identifier: GPL-2.0-or-later
"""Normalize NaT control and operands in the branchless A1–A5 generator."""

import re

from FullDecode.forms import ALU
from Integer import check as c
from SlotControl.alu_nat_trace import validate


def generate_fast_nat_trace(root):
    target = root / "target/ia64"
    source = c.stripped((target / "translate/translate.c").read_text(encoding="utf-8"))
    modes, _, supported, tail = c.fast_sections(source)
    c.require(c.compact(tail.partition(";")[2]) == c.compact("""
        old_nat = ia64_nat_known(ctx, op->destination);
        new_nat = ia64_nat_result_known(ctx, insn, old_nat);
        if (new_nat == IA64_NAT_UNKNOWN || new_nat != old_nat) {
            TCGv_i64 nat = tcg_temp_new_i64();
            TCGv_i64 bit;
            if (new_nat != IA64_NAT_UNKNOWN) { bit = tcg_constant_i64(new_nat); }
            else if (immediate) { bit = ia64_gen_gr_nat_read(op->source2); }
            else {
                bit = tcg_temp_new_i64();
                tcg_gen_or_i64(bit, ia64_gen_gr_nat_read(op->source1), ia64_gen_gr_nat_read(op->source2));
            }
            tcg_gen_deposit_i64(nat, cpu_nat[0], bit, op->destination, 1);
            tcg_gen_movcond_i64(TCG_COND_NE, cpu_nat[0], cpu_pr[insn->qp],
                               tcg_constant_i64(0), nat, cpu_nat[0]);
        }
        ctx->reg.current_qp_known = false;
        ctx->reg.current_qp_value = false;
        return true;
    """), "Unexpected branchless A1–A5 NaT trace")
    validate(source, "ia64_nat_or", """
        if (a == IA64_NAT_SET || b == IA64_NAT_SET) { return IA64_NAT_SET; }
        if (a == IA64_NAT_CLEAR && b == IA64_NAT_CLEAR) { return IA64_NAT_CLEAR; }
        return IA64_NAT_UNKNOWN;
    """)
    enum = re.search(r"enum IA64KnownNat\s*\{(.*?)\}", source, re.S)
    c.require(enum is not None, "Missing C NaT fact values")
    fact_values = dict(re.findall(r"IA64_NAT_(\w+)\s*=\s*(-?\d+)", enum[1]))
    c.require(set(fact_values) == {"CLEAR", "SET", "UNKNOWN"} and len(set(fact_values.values())) == 3,
              "The packed NaT fact discriminators must be distinct")
    result = c.function(source, "ia64_nat_result_known")
    result_cases = c.cases(c.switches(result, "ia64_nat_result_policy(insn)")[0][2].replace("IA64_NAT_RESULT_", "IA64_OP_"))
    prefix = c.compact(result.partition("switch")[0])
    c.require(prefix == "IA64KnownNatr2=ia64_nat_known(ctx,insn->operands.common.source1);"
              "IA64KnownNatr3=ia64_nat_known(ctx,insn->operands.common.source2);",
              "Unexpected branchless NaT source facts")
    policy = c.function(source, "ia64_nat_result_policy")
    overrides, _, default = policy.partition("default:")
    c.require(not supported.intersection(re.findall(r"case IA64_OP_(\w+):", overrides)),
              "A branchless A1–A5 opcode now overrides its NaT policy")
    c.require(c.compact(default) ==
              "return(unsigned)insn->opcode<IA64_OP_COUNT?"
              "ia64_opcode_properties[insn->opcode].nat_policy:IA64_NAT_RESULT_UNKNOWN;}",
              "Unexpected default NaT policy")
    table = dict(re.findall(r"IA64_OPCODE\((\w+),\s*INTEGER,\s*true,\s*(\w+)\)",
                            (target / "decode/opcode.inc").read_text(encoding="utf-8")))
    lines = ["namespace IA64Alu", "", "def cFastNaTKind : Opcode → Option NaTInputs"]
    for tag in ALU:
        if tag not in supported:
            lines.append(f"  | .{tag} => none")
            continue
        fact_rule = c.compact(result_cases[table[tag]])
        mode = c.compact(modes[tag])
        variants = {
            ("returnr3;", "immediate=true;break;"): "right",
            ("returnia64_nat_or(r2,r3);", "immediate=false;break;"): "both",
        }
        c.require((fact_rule, mode) in variants, f"Unsupported {tag} branchless NaT source mode")
        lines.append(f"  | .{tag} => some .{variants[fact_rule, mode]}")
    return "\n".join(lines) + f"""

private def cNewNaTFact (kind : NaTInputs) (a b : PackedNaTFact) : PackedNaTFact :=
  if kind = .right then b
  else if a = .set ∨ b = .set then .set
  else if a = .clear ∧ b = .clear then .clear
  else .unknown

private def cNewNaTBit (kind : NaTInputs) (new : PackedNaTFact)
    (l r : AluGR) (order : ReadEvaluation) : List PackedNaTOp × PackedNaTArg :=
  if new = .clear then ([], .constant {fact_values["CLEAR"]})
  else if new = .set then ([], .constant {fact_values["SET"]})
  else if kind = .right then cPackedRead r 1
  else
    let combined := PackedNaTArg.temp 1
    if order = .leftFirst then
      let (first, left) := cPackedRead l 2
      let (second, right) := cPackedRead r (if l = 0 then 2 else 3)
      (first ++ second ++ [.or combined left right], combined)
    else
      let (first, right) := cPackedRead r 2
      let (second, left) := cPackedRead l (if r = 0 then 2 else 3)
      (first ++ second ++ [.or combined left right], combined)

def cFastPackedNat (kind : NaTInputs) (dst l r : AluGR) (qp : IA64Tcg.Predicate)
    (clear set : Nat → BitVec 64) (order : ReadEvaluation) : List PackedNaTOp :=
  let facts := cPackedNaTFact clear set
  let old := facts dst
  let new := cNewNaTFact kind (facts l) (facts r)
  if new = .unknown ∨ new ≠ old then
    let (ops, bit) := cNewNaTBit kind new l r order
    ops ++ [.deposit (.temp 0) (.word 0) bit dst.val, .conditionalWrite qp (.temp 0)]
  else []

end IA64Alu
"""
