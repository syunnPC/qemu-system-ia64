# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift instruction breakpoint matching and the native Debug vector arm."""

import re
from pathlib import Path
import tempfile

from ExceptionEntry import check


def generate(root, mmu_source=None):
    def read(relative):
        return check.uncomment((root / "target/ia64" / relative).read_text(encoding="utf-8"))

    header = read("cpu.h")
    mmu = read("arch/mmu.c") if mmu_source is None else check.uncomment(mmu_source)
    arch = read("arch/exception.c")
    terms = check.Terms(header)
    translator = read("translate/translate.c")
    check.expect(
        check.body(translator, "ia64_tr_translate_insn"),
        "ia64_gen_set_ri_tracked(ctx,slot);ia64_gen_check_instruction_debug(ctx,bundle_ip,slot);"
        "if(!known_nullified&&ia64_insn_may_modify_native_trap_psr(&insn)){"
        "ia64_gen_snapshot_psr_before_insn();ctx->restart.native_trap_saved_psr=true;}"
        "if(ia64_insn_is_empty_hint(&insn)&&!(record_iipa&&track_iipa_for_insn)&&"
        "!ctx->restart.track_psr_suppression){ia64_gen_check_sequential_native_traps(&insn,skip_x_slot);"
        "ia64_gen_advance_restart_point(ctx,bundle_ip,slot,skip_x_slot);"
        "ctx->restart.instruction_group_start=ctx->restart.next_instruction_group_start;continue;}"
        "if(ctx->restart.track_psr_suppression){TCGv_i64suppression=tcg_temp_new_i64();"
        "tcg_gen_andi_i64(suppression,cpu_psr,IA64_PSR_FAULT_SUPPRESS_MASK);"
        "tcg_gen_st_i64(suppression,tcg_env,offsetof(CPUIA64State,"
        "exception_state.psr_suppression_before_insn));}"
        "if(ia64_gen_insn(ctx,&insn,record_iipa&&track_iipa_for_insn)){",
        "returning instruction debug helper continues before the slot body", full=False,
    )
    check.expect(
        check.body(translator, "ia64_insn_may_modify_native_trap_psr"),
        "switch(insn->opcode){caseIA64_OP_SSM:caseIA64_OP_RSM:"
        "returninsn->operands.system.immediate&IA64_PSR_IC;"
        "caseIA64_OP_MOV_GRPSR:returntrue;default:returnfalse;}",
        "native scalar retains the live PSR for completion",
    )
    check.expect(
        check.body(translator, "ia64_insn_is_empty_hint"),
        "switch(insn->opcode){caseIA64_OP_NOP:caseIA64_OP_HINT_I:caseIA64_OP_HINT_B:"
        "caseIA64_OP_HINT_F:caseIA64_OP_HINT_X:caseIA64_OP_BRP:returntrue;default:returnfalse;}",
        "scalar slot cannot take the hint-only exit",
    )

    def w(expression, operands=None):
        expr = re.sub(r"UINT64_C\((0x[\da-fA-F]+|\d+)\)", r"\1ULL", expression)
        return terms.word(expr, operands).replace(" : Word)", " : BitVec 64)")

    check.expect(check.body(read("helper/helper-mmu.c"), "helper_instruction_debug"),
                 "ia64_check_instruction_debug(env,address,slot);", "instruction debug helper ABI")
    cpl = check.get_match(r"return([^;]+);", check.body(header, "ia64_psr_cpl"),
                          "instruction debug CPL", full=True)[1]
    plm = check.get_match(r"return([^;]+);", check.body(mmu, "ia64_debug_plm_match"),
                          "instruction debug privilege mask", full=True)[1]
    lhs, rhs = check.get_match(r"return([^;]+)==([^;]+);", check.body(mmu, "ia64_debug_address_match"),
                               "instruction breakpoint comparison", full=True).groups()
    hi, count, mask, cut, enable = check.get_match(
        r"constuint64_tfixed_mask=([^;]+);unsignedpair;"
        r"for\(pair=0;pair<([^;]+);pair\+\+\)\{"
        r"uint64_tbreakpoint=env->ibr\[pair\*2\];uint64_tcontrol=env->ibr\[pair\*2\+1\];"
        r"uint64_tmask=([^;]+);mask&=([^;]+);"
        r"if\((\(control&\(1ULL<<\d+\)\))&&ia64_debug_plm_match\(control,access_level\)&&"
        r"ia64_debug_address_match\(address,breakpoint,mask\)\)\{returntrue;\}\}returnfalse;",
        check.body(mmu, "ia64_instruction_breakpoint_match"), "implemented IBR pairs", full=True,
    ).groups()
    n, d = check.get_match(r"(IA64_IBR_IMPLEMENTED_COUNT)/(\d+)", count, "IBR pair count",
                           full=True).groups()
    pairs = int(check.macro(header, n), 0) // int(d)
    if not 0 < pairs <= int(check.macro(header, "IA64_IBR_COUNT"), 0) // 2:
        raise ValueError("invalid number of implemented IBR pairs")
    db, id_bit, ic, isr, code = check.get_match(
        r"if\(!\(env->psr&(IA64_PSR_\w+)\)\|\|\(env->psr&(IA64_PSR_\w+)\)\|\|"
        r"!ia64_instruction_breakpoint_match\(env,address,ia64_psr_cpl\(env->psr\)\)\)\{return;\}"
        r"if\(env->psr&(IA64_PSR_\w+)\)\{env->cr_ifa=address;\}"
        r"env->cr_isr=(IA64_ISR_\w+);ia64_raise_exception\(env,(IA64_EXCP_\w+),address,0,slot\);",
        check.body(mmu, "ia64_check_instruction_debug"), "instruction debug guard and packet", full=True,
    ).groups()
    debug_code = int(check.get_match(rf"\b{code}\s*=\s*(\d+)\s*,", header, "debug exception ABI")[1])
    vector = int(check.get_match(rf"\[{code}\]\s*=\s*(0x[\da-fA-F]+)\s*,", arch,
                                 "debug exception vector")[1], 0)
    dispatch = check.body(arch, "ia64_cpu_do_interrupt")
    delivery = check.body(arch, "ia64_deliver_exception")
    check.expect(dispatch, "fault_addr=cpu->env.cr_ifa;switch(excp){", "debug fault address", full=False)
    check.expect(dispatch, "caseIA64_EXCP_DEBUG:break;", "debug keeps prepared IFA", full=False)
    check.expect(check.body(arch, "ia64_exception_writes_ifa"),
                 "caseIA64_EXCP_DEBUG:returntrue;", "debug delivers IFA when collecting", full=False)
    check.expect(delivery, "caseIA64_EXCP_DEBUG:caseIA64_EXCP_LOWER_PRIVILEGE:"
                 "isr_status=cpu->env.cr_isr;break;", "debug delivers execute ISR", full=False)
    if re.search(r"caseIA64_EXCP_DEBUG:", check.body(arch, "ia64_exception_uses_psr_ri_slot")):
        raise ValueError("instruction debug dispatch replaced the fault slot")
    control_mask = {"control": "control", "fixed_mask": "fixedMask"}
    # Replace the two C operand names at once so their roles remain distinct.
    left = w(re.sub(r"\breference\b", "candidate", lhs), {"candidate": "address", "mask": "mask"})
    right = w(rhs, {"address": "breakpoint", "mask": "mask"})
    alternatives = " || ".join(
        f"cIbrPair address (breakpoints {index}).1 (breakpoints {index}).2 psr"
        for index in range(pairs)
    )
    return f"""
namespace IA64ExceptionEntry

abbrev Breakpoints := Fin {pairs} → Word × Word
def cIbrPairCount : Nat := {pairs}

def cIbrPair (address breakpoint control psr : BitVec 64) : Bool :=
  let fixedMask := {w(hi)}
  let mask := ({w(mask, control_mask)}) &&& ({w(cut)})
  let cpl := {w(cpl, {"psr": "psr"})}
  ({w(enable, {"control": "control"})} != 0) &&
    ({w(plm, {"control": "control", "access_level": "cpl"})} != 0) &&
    ({left} == {right})

def cIbrMatch (address psr : Word) (breakpoints : Breakpoints) : Bool :=
  {alternatives}

def cDebugGate (address psr : Word) (breakpoints : Breakpoints) : Bool :=
  ((psr &&& {terms.constant(db)} != 0) && (psr &&& {terms.constant(id_bit)} == 0)) &&
    cIbrMatch address psr breakpoints

def cDebugCode : Word := {terms.constant(isr)}
def cDebugNumber : BitVec 32 := {debug_code}
def cDebugCollect (psr : Word) : Bool := psr &&& {terms.constant(ic)} != 0

def cDebugVector (before : Before) (pending : Pending) : Observation × Option Word :=
  let collect := cCollect before.psr
  let saved := if collect then
      ⟨cIip pending.ip, cIpsr before.psr (pending.faultSlot.setWidth 8), before.lastSuccessfulBundle,
        false⟩
    else before.saved
  (observe before ⟨(before.iva &&& ~~~0x7fff) ||| {vector},
    cHandlerPsr before.psr before.dcr,
    before.isr ||| cIsr (pending.faultSlot.setWidth 8) collect before.icInFlight,
    saved, false, true⟩,
    if cDebugCollect before.psr then some pending.faultIp else none)

end IA64ExceptionEntry
"""


def mutation_check(root):
    raw = (root / "target/ia64/arch/mmu.c").read_text(encoding="utf-8")
    old = "mask &= ~UINT64_C(0xf);"
    if raw.count(old) != 1:
        raise ValueError("missing IBR alignment mutation target")
    actual = generate(root, raw.replace(old, "mask &= ~UINT64_C(0x7);"))
    proof = (Path(__file__).with_name("InstructionDebug.lean.inc").read_text(encoding="utf-8")
             .split("theorem ibrPairCount", 1)[0])
    witness = """
theorem addressLowBitWitness :
    cIbrPair 0 8 0x8100000000000008 0 = false ∧
    SDM.ibrPair 0 8 0x8100000000000008 0 = true := by decide
end IA64ExceptionEntry
"""
    with tempfile.TemporaryDirectory(prefix="ia64-instruction-debug-mutation-") as work:
        path = Path(work) / "Check.lean"
        path.write_text(check.generate(root) + actual + proof + witness, encoding="utf-8")
        check.run_lean(Path(work), path, "-DwarningAsError=true")
    print("A1–A5: Lean refuted comparing a byte offset in a bundle breakpoint")
