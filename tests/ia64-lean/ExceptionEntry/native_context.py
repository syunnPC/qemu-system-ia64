# SPDX-License-Identifier: GPL-2.0-or-later
"""Extract the native TB key and first-slot translation context."""

import re

from ExceptionEntry import check
from Tcg import check as tcg
from Tcg.flow import check_flows


def generate(root):
    def read(path):
        return check.uncomment((root / path).read_text(encoding="utf-8"))

    cpu = read("target/ia64/cpu.c")
    translator = read("target/ia64/translate/translate.c")
    header = read("target/ia64/translate/translate.h")
    header = re.sub(r"\b(\d+)u\b", r"\1U", header)
    constants = check.Terms(read("target/ia64/cpu.h") + "\n" + header)
    key = check.body(cpu, "ia64_get_tb_cpu_state")
    check.expect(key, "if(psr&IA64_PSR_IS){", "native TB path excludes IA-32", full=False)
    check.expect(
        key, "uint32_tflags=((uint32_t)psr&(IA64_TB_FLAG_BE|IA64_TB_FLAG_PSR_IC|IA64_TB_FLAG_DT))|"
        "((psr>>(IA64_PSR_CPL_SHIFT-IA64_TB_FLAG_CPL_SHIFT))&"
        "(IA64_TB_FLAG_CPL_MASK|IA64_TB_FLAG_IT|IA64_TB_FLAG_RI_MASK))|"
        "((uint32_t)cpu->env.instruction_group_start<<7);"
        "flags|=(psr&IA64_PSR_FAULT_SUPPRESS_MASK)!=0?IA64_TB_FLAG_PSR_SUPPRESS:0;"
        "flags|=(psr&IA64_PSR_TB)?IA64_TB_FLAG_PSR_TB:0;"
        "flags|=(psr&IA64_PSR_SS)?IA64_TB_FLAG_PSR_SS:0;"
        "flags|=(psr&IA64_PSR_DB)?IA64_TB_FLAG_PSR_DB:0;"
        "flags|=cpu->env.exception_state.psr_i_deferred?IA64_TB_FLAG_IRQ_DEFER:0;"
        "if(likely((cpu->env.nat[0]|cpu->env.nat[1])==0)){flags|=IA64_TB_FLAG_NAT_CLEAR;}"
        "return(TCGTBCPUState){.pc=cpu->env.ip,.flags=flags,};",
        "native TB key and PC", full=False,
    )
    init = check.body(translator, "ia64_tr_init_disas_context")
    check.expect(
        init, "ctx->restart.start_slot=(ctx->base.tb->flags&IA64_TB_FLAG_RI_MASK)>>IA64_TB_FLAG_RI_SHIFT;"
        "if(ctx->restart.start_slot>2){ctx->restart.start_slot=0;}"
        "ctx->restart.current_ri=ctx->restart.start_slot;ctx->restart.current_ri_known=true;"
        "ctx->restart.psr_ic_known=true;ctx->restart.psr_ic=flags&IA64_TB_FLAG_PSR_IC;"
        "ctx->restart.track_iipa=ctx->base.tb->flags&IA64_TB_FLAG_PSR_IC;"
        "ctx->restart.track_psr_suppression=ctx->base.tb->flags&IA64_TB_FLAG_PSR_SUPPRESS;"
        "ctx->restart.native_trap_psr_dynamic=false;ctx->restart.instruction_debug_psr_dynamic=false;",
        "native TB restart facts", full=False,
    )
    check.expect(
        init, "if(flags&IA64_TB_FLAG_NAT_CLEAR){ctx->memory.nat_known_clear[0]=UINT64_MAX;"
        "ctx->memory.nat_known_clear[1]=UINT64_MAX;}else{ctx->memory.nat_known_clear[0]=1;"
        "ctx->memory.nat_known_clear[1]=0;}"
        "ctx->memory.nat_known_set[0]=0;ctx->memory.nat_known_set[1]=0;"
        "ctx->reg.cfm_sof_valid=false;ctx->reg.cfm_sof_checked=0;"
        "ctx->reg.pr_known_zero=0;ctx->reg.pr_known_one=1;"
        "ctx->reg.rse_dirty_known[0]=0;ctx->reg.rse_dirty_known[1]=0;",
        "fresh native TB data facts", full=False,
    )
    check.expect(
        check.body(translator, "ia64_tr_translate_insn"),
        "record_iipa=true;psr_ic_modified=false;for(slot=ctx->restart.start_slot;slot<3;++slot){"
        "ctx->restart.native_trap_saved_psr=false;",
        "first emitted slot starts from the TB key", full=False,
    )
    check_flows(translator, cpu, read("target/ia64/translate/translate.h"),
                read("target/ia64/decode/opcode.inc"), tcg.OPCODES)
    loop = check.body(translator, "ia64_tr_translate_insn")
    check.expect(loop, "if(!known_nullified&&ia64_insn_may_set_psr_ic(&insn)){"
                 "ctx->restart.track_iipa=true;}"
                 "if(!known_nullified&&ia64_insn_may_modify_psr_ic(&insn)){psr_ic_modified=true;}"
                 "track_iipa_for_insn=ctx->restart.track_iipa;",
                 "per-bundle IIPA fact collection", full=False)
    check.expect(loop, "ia64_gen_advance_restart_point(ctx,bundle_ip,slot,skip_x_slot);"
                 "ia64_update_nat_known(ctx,&insn);ia64_update_cached_register_state(ctx,&insn);",
                 "retired slot propagates cached register facts", full=False)
    check.expect(loop, "if(track_iipa_for_insn&&!psr_ic_modified){record_iipa=false;}",
                 "same-bundle IIPA suppression after a recorded slot", full=False)
    check.expect(loop, "ctx->restart.track_psr_suppression="
                 "!ia64_current_insn_cannot_execute(ctx,&insn)&&"
                 "ia64_insn_may_set_fault_suppression(&insn);",
                 "next slot architectural suppression tracking", full=False)
    for helper in ("ia64_insn_may_set_psr_ic", "ia64_insn_may_modify_psr_ic",
                   "ia64_insn_may_set_fault_suppression"):
        effect = check.body(translator, helper)
        check.expect(effect, "default:returnfalse;", helper, full=False)
        covered = set(re.findall(r"caseIA64_OP_(\w+):", effect))
        if covered.intersection(tcg.OPCODES):
            raise ValueError(f"scalar instruction changes restart context via {helper}")
    check.expect(check.body(translator, "ia64_insn_may_modify_psr_ri"),
                 "returninsn->opcode==IA64_OP_MOV_GRPSR;", "scalar keeps the tracked RI")

    def tb(name):
        return constants.constant("IA64_TB_FLAG_" + name)

    def psr(name):
        return constants.constant("IA64_PSR_" + name)

    return f"""
namespace IA64ExceptionEntry

open IA64Add

def cNativeFlags (psr nat0 nat1 : Word) (group deferred : Bool) : Word :=
  ((psr.setWidth 32).setWidth 64 &&& ({tb("BE")} ||| {tb("PSR_IC")} ||| {tb("DT")})) |||
  ((psr >>> ({psr("CPL_SHIFT")} - {tb("CPL_SHIFT")})) &&&
    ({tb("CPL_MASK")} ||| {tb("IT")} ||| {tb("RI_MASK")})) |||
  ((BitVec.ofBool group).setWidth 64 <<< 7) |||
  (if psr &&& {psr("FAULT_SUPPRESS_MASK")} ≠ 0 then {tb("PSR_SUPPRESS")} else 0) |||
  (if psr &&& {psr("TB")} ≠ 0 then {tb("PSR_TB")} else 0) |||
  (if psr &&& {psr("SS")} ≠ 0 then {tb("PSR_SS")} else 0) |||
  (if psr &&& {psr("DB")} ≠ 0 then {tb("PSR_DB")} else 0) |||
  (if deferred then {tb("IRQ_DEFER")} else 0) |||
  (if nat0 ||| nat1 = 0 then {tb("NAT_CLEAR")} else 0)

def cEntryRi (flags : Word) : Word :=
  let start := (flags &&& {tb("RI_MASK")}) >>> {tb("RI_SHIFT")}
  if 2 < start then 0 else start

def cKeyIc (flags : Word) : Bool := flags &&& {tb("PSR_IC")} ≠ 0

def cKeyDebug (flags : Word) : Bool := flags &&& {tb("PSR_DB")} ≠ 0

def cKeyStep (flags : Word) : Bool := flags &&& {tb("PSR_SS")} ≠ 0

def cKeyVirtual (flags : Word) : Bool := flags &&& {tb("IT")} ≠ 0

def cKeySuppress (flags : Word) : Bool := flags &&& {tb("PSR_SUPPRESS")} ≠ 0

def cKeyNatClear (flags : Word) : Bool := flags &&& {tb("NAT_CLEAR")} ≠ 0

def cFirstContext (flags : Word) (va pa stop : Bool) : Context :=
  ⟨some (cEntryRi flags), some (cKeyIc flags), true, cKeySuppress flags, false,
    cKeyDebug flags, false, cKeyStep flags, cKeyVirtual flags, va, pa, stop⟩

def cNativePc (control : IA64Slot.State) : Word := control.ip

def cKeyFromState (s : Joined α) (deferred : Bool) : Word :=
  cNativeFlags s.control.psr (s.data.natWord 0) (s.data.natWord 1) s.control.groupStart deferred

def cNativeTb (s : Joined α) (deferred : Bool) : Option (Word × Word) :=
  if s.control.psr &&& {psr("IS")} ≠ 0 then none
  else some (cNativePc s.control, cKeyFromState s deferred)

def cFollowingScalarContext (c : Context) (nextSlot : Word) (trackIipa icModified va pa stop : Bool) : Context :=
  {{ c with
    knownRI := some nextSlot
    record := c.record && !(trackIipa && !icModified)
    trackSuppression := false
    vaImplemented := va
    paImplemented := pa
    stopAfter := stop }}

end IA64ExceptionEntry
"""
