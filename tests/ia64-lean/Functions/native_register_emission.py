# SPDX-License-Identifier: GPL-2.0-or-later
"""Recognize every native MOV_PR_ROT_IMM emitter edge and its helper ABI."""

import re

from Integer.check import cases, compact, require, switches
from SlotControl import alu, check, movl
from SlotControl.reify import fixed, function, numeric_macro, recognize

TRANSLATOR = "target/ia64/translate/translate.c"
GENERATOR = "target/ia64/translate/gen-system.c"

# These blocks select the ordered slot effects in NativeRegisterEmission.
CONTROL = {
    "ia64_gen_insn": "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d",
    "ia64_gen_dispatch": "3bc4394b720eecbf04ab698867bd569d144c6b7f4d41adce9a1d07e495e2755b",
    "ia64_gen_prepare_insn": "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703",
    "ia64_gen_predicated_integer": "53f09bc44584f64be7304ead42ece8982c0fe9a4f5413c659fcbd2fcd9d432d7",
    "ia64_insn_required_integer_feature": "fb503583563814860d372f87a8a937ee3b6266c2b5f51884b642ca30f5fc7965",
    "ia64_tr_translate_insn": "20bcdf87f0506b2138d5b738068091c1edb0625ebab566ba3c0c32dd5380cc38",
    "ia64_decode_insn_for_model": "f2907b38c98affd6743f81327b487e5aace781b845e6b57d85d55c921d5986a8",
    "ia64_update_fp_written_state": "bae359d0c7a6b6a4f0236953f59b7c2f9f54d6b749f310a9fea00fb5f2c6a062",
    "ia64_invalidate_fp_state": "23e52d7f7595b5abf1847129b949fbce8b1fd41c7fd4e540bfee410ed9ec1142",
    "ia64_insn_may_modify_psr_ri": "82d0fd9eeb8916728540acda46aae41af5e22dab656d9d973af56d66afd4cc1a",
    "llvm_bundle_weight": "eb0a7874e9a13f0666305ecbda7789881aab80368d26a07a9e281732e5c20d94",
}


def lift(root):
    gen = function(check.load(root, GENERATOR), "ia64_gen_system")
    start, end, body = switches(gen)[0]
    require(compact(gen[:start]) ==
            "constIA64SystemOperands*op=&insn->operands.system;"
            "constuint64_tnext_ip=insn->address+16;switch(insn->opcode)"
            and compact(gen[end+1:]) == "returnIA64_GEN_CONTINUE;",
            "changed system generator entry or continuation")
    lifted = re.fullmatch(
        r"gen_helper_write_pr\(tcg_env,tcg_constant_i64\(op->immediate\),"
        r"tcg_constant_i64\((0x[0-9a-fA-F]+)ULL\)\);break;",
        compact(cases(body)["MOV_PR_ROT_IMM"]))
    require(lifted is not None, "unexpected I24 system generator operations")
    require(compact(cases(body)["MOV_CURRENT_IP"]) ==
            "if(op->destination!=0){tcg_gen_movi_i64(cpu_gr[op->destination],insn->address);"
            "ia64_gen_gr_nat_clear(insn,op->destination);}break;",
            "unexpected current-IP generator operations")
    require(compact(cases(body)["MOV_UMGR"]) ==
            "{TCGv_i64val=tcg_temp_new_i64();tcg_gen_andi_i64(val,cpu_psr,IA64_PSR_UM_WRITABLE_MASK);"
            "ia64_gen_gr_write_nat_clear(insn,op->destination,val);break;}",
            "unexpected user-mask generator operations")
    require(compact(cases(body)["MOV_PSRGR"]) ==
            "{TCGv_i64val=tcg_temp_new_i64();ia64_gen_check_virtualization(insn);"
            "tcg_gen_andi_i64(val,cpu_psr,UINT64_C(0xffffffff)|(UINT64_C(3)<<35));"
            "ia64_gen_gr_write_nat_clear(insn,op->destination,val);break;}",
            "unexpected PSR-read generator operations")
    require(compact(cases(body)["MOV_RRGR"]) ==
            "{TCGv_i64val=tcg_temp_new_i64();ia64_gen_check_nat_register(insn,op->source);"
            "ia64_gen_check_virtualization(insn);gen_helper_mov_rrgr_read(val,tcg_env,ia64_gr_src(op->source));"
            "ia64_gen_gr_write_nat_clear(insn,op->destination,val);break;}",
            "unexpected RR-read generator operations")

    translator = check.load(root, TRANSLATOR)
    for name, digest in {
        "ia64_gen_check_privileged": "620248de833bf8caa0e491a883d919f318dc483f1ffdb98ccab8780d05735112",
        "ia64_gen_check_virtualization": "95bc28101c55b88fc8f7755c58e3808fcb86d6b60d81469b13c21db4d29225d9",
        "ia64_gen_check_gr_in_frame": "4b9ca805eec9cdc795b6bad464a631a2df1fe0d1dbb570268fb29b134db04485",
        "ia64_gen_raise_exception": "be4f82afe4605984a398263e0b2ac956e2e511b313488836e1cbbba33a32b319",
        "ia64_gen_check_nat_consumption": "38757c4729da981b7c099a0fce084307b271fe00ef1ee14c53bb604dbdb49346",
        "ia64_gen_check_nat_register": "0a1676f2f32a24323ba5a87fe5e1142e1dab0faf000a4865867720c9968e5af6",
        "ia64_gen_gr_write_nat_clear": "e1fb633228019de1d29e1c611352d113951c1975ae76a66ac9691161616aea86",
        "ia64_gen_gr_nat_clear": "88d9a97e1c3bebefc21a1b185102f57e5f7376b32ee9959f7cb41ec249c7158f",
        "ia64_gen_note_stacked_gr_write": "0f6d9ad83a04614eff929c5223b1d63831fc23ac1bebecc3a9e2f1ea010906cb",
        "ia64_nat_known": "8f49c86bb608b848edb1db827fced9ce54130df7e9f9bb9b63d482ff6d49f908",
        "ia64_gr_src": "0367b74cf8a2173c363c30ab1647ddfef6968ea4426865f6b0df6dd5258e3b53",
    }.items():
        fixed(translator, name, digest)
    operations = check.load(root, "tcg/tcg-op.c")
    for name, digest in {
        "tcg_gen_shr_i64": "8c03d392fc9bdfc6928a97259ae7935b26503d7f05bfa02708afc3e7cb6ef806",
        "tcg_gen_shl_i64": "e8b5e2fb191a31ccd5a6f4c89ebdb219908babe006029fc62893e805ceee84c6",
        "tcg_gen_op4ii_i32": "16e430da500247e4f32b5fbd5f6c0f5ae3375e80a71272ce92e609fd4d3fd464",
        "tcg_gen_brcondi_i32": "297f55d0ccb1d80e7221828feaaabf7fed0d4f9522307dec858b21757e0b8dc7",
        "tcg_gen_brcond_i32": "a237c8b5baf238ae1a881231ef4ead3377c7835b2b7b6969b36ada1255729fab",
        "tcg_gen_ld8u_i32": "0cb01ef5246a31fcb83d2d7c467e01f1dc47b731e232793a8703b26256ae9881",
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_shri_i64": "183bd64646682ceb96ed1e4fdb30049bedc77154e35a54a39a7235b8728711e4",
        "tcg_gen_shli_i64": "3bd6729e8ab872b3a256d4e6c7e76d539ca69e8d0b8236cbad593b90c58b906f",
    }.items():
        fixed(operations, name, digest)
    for name, digest in CONTROL.items():
        fixed(translator, name, digest)
    classifiers = alu.CLASSIFIERS | {
        name: movl.CONTROL[name]
        for name in ("ia64_insn_is_empty_hint", "ia64_insn_writes_gr_r1",
                     "ia64_insn_generator", "ia64_insn_psr_ic_must_be_clear",
                     "ia64_insn_fp_read_sets", "ia64_insn_fp_write_sets")
    }
    table = check.load(root, "target/ia64/decode/opcode.inc")
    ordinal = {op: index for index, op in enumerate(re.findall(r"IA64_OPCODE\((\w+),", table))}
    transfer = {"MOV_PR_ROT_IMM", "MOV_BRGR", "MOV_GRBR", "MOV_PRGR", "MOV_GRPR", "MOV_CURRENT_IP", "MOV_UMGR", "MOV_PSRGR", "MOV_RRGR"}
    for name, digest in classifiers.items():
        body = fixed(translator, name, digest)
        tags = set(re.findall(r"IA64_OP_(\w+)", body))
        expected = {"MOV_PSRGR", "MOV_RRGR"} if name == "ia64_insn_is_privileged" else set()
        require(transfer.intersection(tags) == expected, f"Register transfer changed classification for {name}")
        for start, end in re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", body):
            require(not any(ordinal[start] <= ordinal[op] <= ordinal[end] for op in transfer),
                    f"I24 now falls in an opcode range of {name}")
    recognize(translator, "ia64_gen_predicate_skip", """
        TCGLabel *skip;
        if (insn->qp == 0 || insn->opcode == IA64_OP_BR_WEXIT ||
            insn->opcode == IA64_OP_BR_WTOP) {
            return NULL;
        }
        if (ctx->reg.current_qp_known && ctx->reg.current_qp_value) {
            return NULL;
        }
        skip = gen_new_label();
        if (ctx->reg.current_qp_known) {
            tcg_gen_br(skip);
        } else {
            tcg_gen_brcondi_i64(TCG_COND_EQ, qp_value, 0, skip);
        }
        return skip;
    """)
    recognize(translator, "ia64_gen_predicate_end", """
        if (skip != NULL) {
            gen_set_label(skip);
        }
    """)
    recognize(translator, "ia64_predicate_known", """
        uint64_t bit = UINT64_C(1) << reg;
        if (ctx->reg.pr_known_zero & bit) {
            return IA64_PREDICATE_ZERO;
        }
        if (ctx->reg.pr_known_one & bit) {
            return IA64_PREDICATE_ONE;
        }
        return IA64_PREDICATE_UNKNOWN;
    """)
    recognize(translator, "ia64_gen_lookup_or_exit", """
        if (ctx->base.tb->flags & IA64_TB_FLAG_IRQ_DEFER) {
            tcg_gen_exit_tb(NULL, 0);
        } else {
            tcg_gen_lookup_and_goto_ptr();
        }
    """)
    recognize(translator, "ia64_gen_save_fault_slot_for_exit", """
        if (ctx->restart.current_ri_known) {
            ia64_gen_set_fault_slot(ctx->restart.current_ri);
        } else {
            ia64_gen_save_fault_slot_from_ri();
        }
    """)
    recognize(translator, "ia64_gen_set_fault_slot", """
        tcg_gen_st_i32(tcg_constant_i32(slot), tcg_env,
                       offsetof(CPUIA64State, exception_state.fault_slot));
    """)

    outer = compact(function(translator, "ia64_tr_translate_insn"))
    for sequence in (
        "ctx->restart.native_trap_saved_psr=false;if(skip_x_slot&&slot==2){continue;}",
        "ia64_gen_set_ri_tracked(ctx,slot);ia64_gen_check_instruction_debug(ctx,bundle_ip,slot);",
        "tcg_gen_andi_i64(suppression,cpu_psr,IA64_PSR_FAULT_SUPPRESS_MASK);"
        "tcg_gen_st_i64(suppression,tcg_env,"
        "offsetof(CPUIA64State,exception_state.psr_suppression_before_insn));",
        "ia64_gen_check_sequential_native_traps(&insn,skip_x_slot);"
        "ctx->restart.native_trap_saved_psr=false;",
        "ia64_gen_advance_restart_point(ctx,bundle_ip,slot,skip_x_slot);",
    ):
        require(sequence in outer, "unexpected I24 slot control emission")

    cpu = check.load(root, "target/ia64/cpu.h")
    for cause, value in (("ILLEGAL", 2), ("PRIVILEGED_OP", 25), ("VIRTUALIZATION", 33)):
        require(re.search(rf"\bIA64_EXCP_{cause}\s*=\s*{value},", cpu),
                f"changed register transfer exception {cause}")
    require("#defineIA64_PSR_CPL_MASK(3ULL<<32)" in compact(cpu) and
            "#defineIA64_PSR_VM(1ULL<<46)" in compact(cpu), "changed PSR protection bits")
    require(re.search(r"^#define IA64_PSR_UM_WRITABLE_MASK\s+0x3eULL$", cpu, re.M),
            "changed PSR user-mask bits")
    require(re.search(r"^#define IA64_STACKED_GR_BASE\s+32\b", cpu, re.M), "changed stacked boundary")
    require(re.search(r"#define IA64_PSR_FAULT_SUPPRESS_MASK\s+\\\s+"
                      r"\(IA64_PSR_ID \| IA64_PSR_DA \| IA64_PSR_DD \| IA64_PSR_ED \| IA64_PSR_IA\)",
                      cpu) is not None,
            "changed I24 suppression snapshot mask")
    shifts = [numeric_macro(cpu, "IA64_PSR_" + name, r"\(1ULL << (\d+)\)")
              for name in ("ID", "DA", "DD", "ED", "IA")]
    mask = sum(1 << shift for shift in shifts)

    header = check.load(root, "target/ia64/helper.h")
    for declaration in (
        "DEF_HELPER_3(write_pr,void,env,i64,i64)",
        "DEF_HELPER_FLAGS_3(instruction_debug,TCG_CALL_NO_WG,void,env,i64,i32)",
        "DEF_HELPER_FLAGS_7(check_native_traps,TCG_CALL_NO_WG,void,env,i64,i64,i32,i32,i64,i64)",
        "DEF_HELPER_1(clear_psr_fault_suppression,void,env)",
    ):
        require(declaration in compact(header), f"changed helper declaration {declaration}")

    llvm = compact(function(check.load(root, "contrib/ia64-llvm/insn.h"), "ia64_llvm_insn_supported"))
    require(not transfer.intersection(re.findall(r"IA64_OP_(\w+)", llvm)) and
            "default:returnfalse;" in llvm,
            "I24 is no longer exclusively translated through TCG")
    return (f"def cI24WriteMask : BitVec 64 := {lifted[1]}\n"
            f"def cI24SuppressionMask : BitVec 64 := {mask}\n")

