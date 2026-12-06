# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the literal generic TCG value operations of native A1–A5."""

import re

from FullDecode.forms import ALU
from Integer import check as c


OPCODES = {"add", "addi", "sub", "subi", "and", "andi", "or", "xor",
           "ori", "xori", "not", "shli", "shri", "movi", "ext32u"}

OPERANDS = {
    "cpu_gr[op->destination]": ".dst",
    "ia64_gr_src(op->source1)": ".left",
    "ia64_gr_src(op->source2)": ".right",
    "op->immediate": ".imm",
    "cpu_pr[insn->qp]": ".pred",
    "tcg_constant_i64(0)": ".constZero",
    "TCG_COND_NE": ".ne",
    "TCG_COND_EQ": ".eq",
}


def lift_value_body(text, helper, fields=None, temporaries=None):
    fields = OPERANDS.copy() if fields is None else fields.copy()
    temporaries = [] if temporaries is None else temporaries

    def argument(text):
        if text in fields:
            return fields[text]
        if text.isdecimal():
            return f".literal {int(text)}"
        raise ValueError(f"Unexpected A1–A5 TCG operand {text}")

    operations = []
    for statement in c.compact(text).split(";"):
        if statement in ("", "break"):
            continue
        alloc = re.fullmatch(r"(?:TCGv_i64)?(\w+)=tcg_temp_new_i64\(\)", statement)
        if alloc:
            fields[alloc[1]] = f".temp {len(temporaries)}"
            temporaries.append(alloc[1])
            continue
        constant = re.fullmatch(r"TCGv_i64(\w+)=tcg_constant_i64\(op->immediate\)", statement)
        if constant:
            fields[constant[1]] = ".constImm"
            continue
        call = re.fullmatch(r"(?:tcg_gen_(\w+)_i64|(ia64_gen_addp4_result))\((.*)\)", statement)
        c.require(call is not None, f"Unexpected A1–A5 TCG statement {statement}")
        args = [argument(arg) for arg in c.arguments(call[3])]
        if call[2]:
            operations.extend(lift_value_body(helper, None,
                dict(zip(("dst", "src1", "src3"), args, strict=True)), temporaries))
        elif call[1] == "movcond":
            condition, *rest = args
            operations.append(f"⟨.select {condition}, [{', '.join(rest)}]⟩")
        else:
            c.require(call[1] in OPCODES, f"Unexpected A1–A5 TCG operation {call[1]}")
            operations.append(f"⟨.{call[1]}, [{', '.join(args)}]⟩")
    return operations


def generate_value_emission(root):
    source = c.stripped((root / "target/ia64/translate/gen-integer.c").read_text(encoding="utf-8"))
    ordinary = c.cases(c.switches(c.function(source, "ia64_gen_native_integer_write"))[0][2])
    dispatch = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    helper = c.function(source, "ia64_gen_addp4_result")
    lines = ["namespace IA64Alu", "", "def cOrdinaryValueOps : Opcode → List ValueInsn"]
    for opcode in ALU:
        if opcode in ("ADDP4", "ADDP4_IMM"):
            arm = re.fullmatch(r"if\s*\(op->destination != 0\)\s*\{(.*)\}\s*break;",
                               dispatch[opcode], re.S)
            c.require(arm is not None, f"Missing the A1/A4 standalone value path for {opcode}")
            text, count = re.subn(r"ia64_gen_gr_nat_\w+\([^;]*;", "", arm[1])
            c.require(count == 1, f"Expected one distinct NaT write for {opcode}")
        else:
            text = ordinary[opcode]
        operations = lift_value_body(text, helper)
        lines.append(f"  | .{opcode} => [{', '.join(operations)}]")
    translator = c.stripped((root / "target/ia64/translate/translate.c").read_text(encoding="utf-8"))
    c.require(c.compact(c.function(translator, "ia64_gr_src")) ==
              "returnreg==0?tcg_constant_i64(0):cpu_gr[reg];",
              "A1–A5 register source mapping must substitute a constant for GR0")
    _, value_cases, fast, tail = c.fast_sections(translator)
    write = re.match(r"\s*(tcg_gen_movcond_i64\([^;]+\);)", tail, re.S)
    c.require(write is not None, "Missing the branchless conditional GR write")
    lines.extend(["", "def cFastValueOps : Opcode → Option (List ValueInsn)"])
    for opcode in ALU:
        if opcode not in fast:
            lines.append(f"  | .{opcode} => none")
            continue
        fields = OPERANDS | {"result": ".temp 0"}
        operations = lift_value_body(value_cases[opcode], helper, fields, ["result"])
        operations.extend(lift_value_body(write[1], helper, fields, ["result"]))
        lines.append(f"  | .{opcode} => some [{', '.join(operations)}]")
    return "\n".join([*lines, "", "end IA64Alu", ""])


def generate_frame_emission(root):
    target = root / "target/ia64"
    translator = c.stripped((target / "translate/translate.c").read_text(encoding="utf-8"))
    header = (target / "cpu.h").read_text(encoding="utf-8")
    helpers = c.compact((target / "helper.h").read_text(encoding="utf-8"))
    frame = c.compact(c.function(translator, "ia64_gen_check_gr_in_frame"))
    pattern = (
        r"DisasContext\*ctx=insn->ctx;"
        r"if\(reg==0\)\{ia64_gen_raise_exception\(IA64_EXCP_ILLEGAL,insn->address,"
        r"insn->raw,insn->slot\);return;\}"
        r"if\(reg>=IA64_STACKED_GR_BASE\)\{"
        r"uint8_trequired_sof=reg-IA64_STACKED_GR_BASE\+([0-9]+);TCGLabel\*valid;TCGv_i32cfm_sof;"
        r"if\(required_sof<=ctx->reg.cfm_sof_checked\)\{return;\}valid=gen_new_label\(\);"
        r"if\(ctx->reg.cfm_sof_valid\)\{cfm_sof=ctx->reg.cfm_sof;\}"
        r"else\{cfm_sof=tcg_temp_new_i32\(\);tcg_gen_ld8u_i32\(cfm_sof,tcg_env,"
        r"offsetof\(CPUIA64State,cfm_sof\)\);"
        r"if\(ia64_current_insn_definitely_executes\(ctx,insn\)\)\{"
        r"ctx->reg.cfm_sof=cfm_sof;ctx->reg.cfm_sof_valid=true;\}\}"
        r"tcg_gen_brcondi_i32\(TCG_COND_(GTU|GEU),cfm_sof,reg-IA64_STACKED_GR_BASE,valid\);"
        r"ia64_gen_raise_exception\(IA64_EXCP_ILLEGAL,insn->address,insn->raw,insn->slot\);"
        r"gen_set_label\(valid\);if\(ia64_current_insn_definitely_executes\(ctx,insn\)\)\{"
        r"ctx->reg.cfm_sof_checked=required_sof;\}\}"
    )
    matched = re.fullmatch(pattern, frame)
    c.require(matched is not None, "Unexpected complete stacked-destination emitter")
    raise_body = c.compact(c.function(translator, "ia64_gen_raise_exception"))
    c.require(raise_body ==
              "tcg_gen_movi_i64(cpu_ip,fault_ip);gen_helper_raise_exception(tcg_env,"
              "tcg_constant_i32(exception),tcg_constant_i64(fault_ip),tcg_constant_i64(fault_imm),"
              "tcg_constant_i32(fault_slot));", "Unexpected native exception request operands")
    c.require("DEF_HELPER_5(raise_exception,noreturn,env,i32,i64,i64,i32)" in helpers,
              "The emitted exception request must end the TCG edge")
    stack = re.search(r"^#define\s+IA64_STACKED_GR_BASE\s+(\d+)\b", header, re.M)
    code = re.search(r"\bIA64_EXCP_ILLEGAL\s*=\s*(\d+)\b", header)
    c.require(stack is not None and code is not None, "Missing frame and exception constants")
    required, relation = matched.groups()
    return f"""
namespace IA64Alu

def cFrameOps (dst : IA64Tcg.Reg) (checked : Nat) (cached : Bool)
    (ip raw : BitVec 64) (slot : BitVec 32) : List FrameOp :=
  let failure := [.moveIp ip, .raiseException {code[1]} ip raw slot]
  if dst = 0 then failure
  else if {stack[1]} ≤ dst.val then
    if dst.val - {stack[1]} + {required} ≤ checked then []
    else
      (if cached then [] else [.loadCfmSof]) ++
        [.branchSof .{relation.lower()} (BitVec.ofNat 32 (dst.val - {stack[1]}))] ++ failure ++ [.validLabel]
  else []

end IA64Alu
"""


def generate_gate_emission(root):
    target = root / "target/ia64"
    translator = c.stripped((target / "translate/translate.c").read_text(encoding="utf-8"))
    header = (target / "cpu.h").read_text(encoding="utf-8")
    helpers = c.compact((target / "helper.h").read_text(encoding="utf-8"))
    prepare = c.compact(c.function(translator, "ia64_gen_prepare_insn"))
    c.require("if(ia64_current_insn_cannot_execute(ctx,insn)){*predicate_skip=NULL;"
              "returnIA64_PREPARE_NULLIFIED;}skip=ia64_gen_predicate_skip(ctx,insn,qp_value);" in prepare,
              "A1–A5 known-false predicate must bypass the ordinary body")
    c.require("ctx->reg.current_qp_known=qp_known!=IA64_PREDICATE_UNKNOWN;"
              "ctx->reg.current_qp_value=qp_known==IA64_PREDICATE_ONE;" in prepare,
              "Unexpected current predicate fact assignment")
    c.require(c.compact(c.function(translator, "ia64_predicate_nullifies_insn")) ==
              "returninsn->opcode!=IA64_OP_BR_WEXIT&&insn->opcode!=IA64_OP_BR_WTOP;",
              "Changed integer predication classification")
    c.require(c.compact(c.function(translator, "ia64_current_insn_cannot_execute")) ==
              "returnia64_predicate_nullifies_insn(insn)&&ctx->reg.current_qp_known&&"
              "!ctx->reg.current_qp_value;", "Changed ordinary predicate short circuit")
    gate = c.compact(c.function(translator, "ia64_gen_predicate_skip"))
    compare = re.fullmatch(
        r"TCGLabel\*skip;if\(insn->qp==0\|\|insn->opcode==IA64_OP_BR_WEXIT"
        r"\|\|insn->opcode==IA64_OP_BR_WTOP\)\{returnNULL;\}"
        r"if\(ctx->reg.current_qp_known&&ctx->reg.current_qp_value\)\{returnNULL;\}"
        r"skip=gen_new_label\(\);if\(ctx->reg.current_qp_known\)\{tcg_gen_br\(skip\);\}"
        r"else\{tcg_gen_brcondi_i64\(TCG_COND_(EQ|NE),qp_value,0,skip\);\}returnskip;", gate,
    )
    c.require(compare is not None, "Unknown ordinary predicate branch")
    c.require(c.compact(c.function(translator, "ia64_gen_predicate_end")) ==
              "if(skip!=NULL){gen_set_label(skip);}", "Unknown predicate continuation label")
    body = c.compact(c.function(translator, "ia64_gen_check_instruction_debug"))
    debug = re.fullmatch(
        r"if\(!ctx->restart.instruction_debug_psr_dynamic\)\{"
        r"if\(!\(ctx->base.tb->flags&IA64_TB_FLAG_PSR_DB\)\)\{return;\}"
        r"gen_helper_instruction_debug\(tcg_env,tcg_constant_i64\(address\),"
        r"tcg_constant_i32\(slot\)\);\}else\{"
        r"TCGv_i64enabled=tcg_temp_new_i64\(\);TCGLabel\*done=gen_new_label\(\);"
        r"tcg_gen_andi_i64\(enabled,cpu_psr,IA64_PSR_DB\);"
        r"tcg_gen_brcondi_i64\(TCG_COND_(EQ|NE),enabled,0,done\);"
        r"gen_helper_instruction_debug\(tcg_env,tcg_constant_i64\(address\),"
        r"tcg_constant_i32\(slot\)\);gen_set_label\(done\);\}", body)
    bit = re.search(r"^#define\s+IA64_PSR_DB\s+\(1ULL\s*<<\s*(\d+)\)", header, re.M)
    c.require(debug is not None and bit is not None, "Unknown preissue debug emitter")
    c.require("DEF_HELPER_FLAGS_3(instruction_debug,TCG_CALL_NO_WG,void,env,i64,i32)" in helpers,
              "Unknown instruction-debug helper signature")
    loop = c.compact(c.function(translator, "ia64_tr_translate_insn"))
    c.require("ia64_gen_set_ri_tracked(ctx,slot);ia64_gen_check_instruction_debug(ctx,bundle_ip,slot);" in loop,
              "The ordinary native slot must install RI before debug")
    return f"""
namespace IA64Alu

def cPredicateGate (qp : IA64Tcg.Predicate) (known : Option Bool) : PredicateGate :=
  if known == some false then .nullified
  else if qp = 0 || known == some true then .direct
  else .skipWhen .{compare[1].lower()} qp

def cDebugOps (dynamic enabled : Bool) (ip : BitVec 64) (slot : BitVec 32) :
    List DebugOp :=
  if dynamic then
    [.maskPsr {1 << int(bit[1])}, .branchMasked .{debug[1].lower()}, .instructionDebug ip slot, .continuation]
  else if enabled then [.instructionDebug ip slot] else []

end IA64Alu
"""


def generate_dirty_emission(root):
    target = root / "target/ia64"
    translator = c.stripped((target / "translate/translate.c").read_text(encoding="utf-8"))
    header = (target / "cpu.h").read_text(encoding="utf-8")
    stack = re.search(r"^#define\s+IA64_STACKED_GR_BASE\s+(\d+)\b", header, re.M)
    require_shape = re.fullmatch(
        r"DisasContext\*ctx=insn\?insn->ctx:NULL;uint32_tbit;"
        r"if\(reg<IA64_STACKED_GR_BASE\)\{return;\}bit=reg-IA64_STACKED_GR_BASE;"
        r"if\(ctx&&\(ctx->reg.rse_dirty_known\[bit/(\d+)\]&"
        r"\(UINT64_C\(1\)<<\(bit%(\d+)\)\)\)\)\{return;\}"
        r"tcg_gen_ori_i64\(cpu_rse_gr_dirty\[bit/(\d+)\],"
        r"cpu_rse_gr_dirty\[bit/(\d+)\],1ULL<<\(bit%(\d+)\)\);",
        c.compact(c.function(translator, "ia64_gen_note_stacked_gr_write")),
    )
    c.require(stack is not None and require_shape is not None, "Unsupported stacked GR dirty emitter")
    checked_word, checked_bit, out_word, in_word, out_bit = require_shape.groups()
    return f"""
namespace IA64Alu

def cDirtyOps (reg : IA64Tcg.Reg) (known : Option (Nat → BitVec 64)) : List DirtyOp :=
  if reg.val < {stack[1]} then []
  else
    let bit := reg.val - {stack[1]}
    if (known.map fun words => (words (bit / {checked_word})).getLsbD (bit % {checked_bit})) == some true then []
    else [.ori (bit / {out_word}) (bit / {in_word}) ((1 : BitVec 64) <<< (bit % {out_bit}))]

end IA64Alu
"""


def generate_nat_dispatch(root):
    target = root / "target/ia64/translate"
    source = c.stripped((target / "gen-integer.c").read_text(encoding="utf-8"))
    nat = c.function(source, "ia64_gen_native_integer_nat")
    start = (
        "constIA64IntegerOperands*op=&insn->operands.integer;"
        "if(op->destination==0){return;}"
    )
    c.require(c.compact(nat.partition("switch")[0]) == start,
              "Unsupported zero destination handling in integer NaT dispatch")
    ordinary = c.cases(c.switches(nat)[0][2])
    dispatch = c.cases(c.switches(c.function(source, "ia64_gen_integer"))[0][2])
    lines = ["namespace IA64Alu", "", "def cOrdinaryNatKind : Opcode → NatTransfer"]
    for opcode in ALU:
        standalone = opcode in ("ADDP4", "ADDP4_IMM")
        arm = dispatch[opcode] if standalone else ordinary[opcode]
        if not standalone:
            c.require(c.compact(dispatch[opcode]) ==
                      "ia64_gen_native_integer_write(insn);ia64_gen_native_integer_nat(insn);break;",
                      f"Unexpected {opcode} order between value and NaT emission")
        rule = re.search(
            r"ia64_gen_(gr|integer)_nat_from_([12])\(insn,op->destination,(op->source[12])"
            r"(?:,(op->source[12]))?\);break;",
            c.compact(arm).replace(";}break;", ";break;"),
        )
        c.require(rule is not None, f"Unexpected {opcode} NaT arguments")
        prefix, count, first, second = rule.groups()
        c.require((count == "1") == (second is None), f"Unexpected {opcode} NaT operand count")
        kinds = {"gr": ".base", "integer": ".optimized"}
        indices = {"op->source1": ".left", "op->source2": ".right"}
        variant = (f".unary {kinds[prefix]} {indices[first]}" if count == "1" and second is None
                   else f".binary {kinds[prefix]} {indices[first]} {indices[second]}")
        lines.append(f"  | .{opcode} => {variant}")
    lines.extend(["", "end IA64Alu", ""])
    return "\n".join(lines)
