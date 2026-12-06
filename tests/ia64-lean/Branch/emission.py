# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the ordinary branch destination setup and TB chaining decisions."""

from pathlib import Path
import re

from hashlib import sha256

from Branch.system_terminal import HELPERS as SYSTEM_TERMINAL_HELPERS, generate as generate_system_terminal
from Branch.checked_alat import HELPERS as CHECK_ALAT_HELPERS, generate as generate_checked_alat
from Branch.checked_spec import HELPERS as CHECK_SPEC_HELPERS, generate as generate_checked_spec
from Branch.fp_status import HELPERS as FP_STATUS_HELPERS, generate as generate_fp_status
from Branch.fpsr_effects import generate as generate_fpsr_effects
from Branch.tlb_purge import HELPERS as TLB_PURGE_HELPERS, generate as generate_tlb_purge
from Branch.tlb_insert import HELPERS as TLB_INSERT_HELPERS, generate as generate_tlb_insert
from Branch.b1 import SOURCE_PINS, definition, read
from Integer.check import cases, compact, function, require, switches
from SlotControl import generic_tail
from SlotControl.reify import fixed, lift_debug, lift_restart, lift_success, lift_traps, numeric_macro, recognize

HERE = Path(__file__).resolve().parent


def generate(root):
    translator = read(root, "target/ia64/translate/translate.c")
    for name in ("ia64_all_gr_nats_known_clear", "ia64_gen_lookup_or_exit"):
        digest = sha256(compact(definition(translator, name)).encode()).hexdigest()
        require(digest == SOURCE_PINS[name], f"changed branch chaining input {name}")
    recognize(translator, "ia64_gen_goto_tb_group", """
        uint8_t slot = ctx->branch.goto_tb_slots;
        bool nats_clear = ia64_all_gr_nats_known_clear(ctx);
        ia64_gen_store_instruction_group_start(group_start);
        ia64_gen_save_fault_slot_for_exit(ctx);
        ia64_gen_clear_ri();
        tcg_gen_movi_i64(cpu_ip, dest);
        if (slot < 2 && ctx->memory.direct_chain_nat_safe &&
            !(ctx->base.tb->flags & IA64_TB_FLAG_IRQ_DEFER) &&
            translator_use_goto_tb(&ctx->base, dest)) {
            TCGLabel *lookup = NULL;
            if (!nats_clear) {
                TCGv_i64 nats = tcg_temp_new_i64();
                lookup = gen_new_label();
                tcg_gen_or_i64(nats, cpu_nat[0], cpu_nat[1]);
                tcg_gen_brcondi_i64((ctx->base.tb->flags & IA64_TB_FLAG_NAT_CLEAR)
                                      ? TCG_COND_NE : TCG_COND_EQ,
                                  nats, 0, lookup);
            }
            ctx->branch.goto_tb_slots = slot + 1;
            tcg_gen_goto_tb(slot);
            tcg_gen_exit_tb(ctx->base.tb, slot);
            if (lookup) {
                gen_set_label(lookup);
                ia64_gen_lookup_or_exit(ctx);
            }
        } else {
            ia64_gen_lookup_or_exit(ctx);
        }
    """)
    recognize(translator, "ia64_gen_store_instruction_group_start", """
        tcg_gen_st8_i32(tcg_constant_i32(group_start), tcg_env,
                        offsetof(CPUIA64State, instruction_group_start));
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
    recognize(translator, "ia64_gen_save_fault_slot_from_ri", """
        TCGv_i64 slot64 = tcg_temp_new_i64();
        TCGv_i32 slot32 = tcg_temp_new_i32();
        tcg_gen_extract_i64(slot64, cpu_psr, IA64_PSR_RI_SHIFT, 2);
        tcg_gen_extrl_i64_i32(slot32, slot64);
        tcg_gen_st_i32(slot32, tcg_env,
                       offsetof(CPUIA64State, exception_state.fault_slot));
    """)
    recognize(translator, "ia64_gen_clear_ri", """
        tcg_gen_andi_i64(cpu_psr, cpu_psr, ~IA64_PSR_RI_MASK);
    """)
    header = read(root, "target/ia64/cpu.h")
    lift_debug(translator, header)
    lift_restart(translator, header)
    lift_success(translator, header)
    lift_traps(translator, header)
    for name in ("ia64_gen_prepare_insn", "ia64_gen_predicate_end",
                 "ia64_current_insn_cannot_execute", "ia64_predicate_known",
                 "ia64_predicate_nullifies_insn"):
        require(sha256(compact(definition(translator, name)).encode()).hexdigest()
                == SOURCE_PINS[name], f"changed {name} in branch preparation")
    # These callers' branch cases emit no additional IR or preserve
    # the translation facts used in the selected branch envelope.
    for name, digest in {
        "ia64_update_nat_known": "918ae2cec105993f15c837a12cd3d5f6cfc8227e0a0f318df8d4c53c5d021266",
        "ia64_invalidate_nat_known_for_insn": "7fc3231de0de44f1232bc7f68b818ceebfc9a50badb1d560714a8ac5e52d244c",
        "ia64_invalidate_nat_mask": "fdee1fc7279fa9a0870313f9e4d416e78510ca6f0d85c7eb3de50b35b31db6f5",
        "ia64_gen_self_counted_loop": "8788a7a9f6dd6c91f27b50c3cd75430ed40d33f0c83c97fa726aa8854f83e372",
        "ia64_gen_force_ri_tracked": "f0d4ee86a4ea7894f797b783ad8658d9db07afe683f4096ae69ab0629fd09d02",
        "ia64_gen_set_ri": "b2bfb1878d65f29a476713bb63721d3c76c030c560eac87d07c52fdeeb7a3c50",
        "ia64_gr_src": "0367b74cf8a2173c363c30ab1647ddfef6968ea4426865f6b0df6dd5258e3b53",
        "ia64_gen_note_stacked_gr_write": "0f6d9ad83a04614eff929c5223b1d63831fc23ac1bebecc3a9e2f1ea010906cb",
        "ia64_gen_fill_st1_cloop": "8fca247aa814c6bbd5e0f8199b836bcfe19dbbe342b856bebc0fa4cbfbc44682",
        "ia64_insn_preserves_all_nat_clear": "f59e28b6376b43ac667369130dbc19e86a037893a7e40ce91c1d045166cf8f92",
        "ia64_insn_may_swap_banked_gr": "c1b7e976f3cc98ca9c14468f5800f221fc0f74af032431dc56c709a08036e92c",
        "ia64_insn_may_rewrite_stacked_gr_view": "233717b072b28fe7085d7750b3532af70d727b6e80fc95c797bf7104f0f3e808",
        "ia64_gen_clear_unc_compare_targets": "04f95927e1a8f2802efc8669432d230cf2680a54ded08572dca135da849ec546",
        "ia64_update_fp_written_state": "bae359d0c7a6b6a4f0236953f59b7c2f9f54d6b749f310a9fea00fb5f2c6a062",
        "ia64_update_psr_ic_known": "24d7df35d08f16ebf2e139cd40ee90a4981a5b3c0027213043746611d3dd7eb9",
        "ia64_update_predicate_known": "1d1d365ad04c9960a27a294f5925dbf429b5ea6ff9d9e15d509b3d0070fc9493",
        "ia64_update_rse_dirty_known": "194633551f5a08ac3bf1f6b2dd7b4f683be0fac934254dcd983524385d471bef",
        "ia64_invalidate_fp_state": "23e52d7f7595b5abf1847129b949fbce8b1fd41c7fd4e540bfee410ed9ec1142",
        "ia64_update_cached_register_state": "b2e1c0f00c5db6ae32e840649e327a5990787555ebd31f3cbdd625fb8ba2bc9a",
    }.items():
        require(sha256(compact(definition(translator, name)).encode()).hexdigest() == digest,
                f"changed branch facts in {name}")
    fixed(translator, "ia64_gen_insn",
          "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d")
    fixed(translator, "ia64_gen_raise_exception",
          "be4f82afe4605984a398263e0b2ac956e2e511b313488836e1cbbba33a32b319")
    lb = numeric_macro(header, "IA64_CPUID4_LB", r"\(1ULL << (\d+)\)")
    illegal_match = re.search(r"\bIA64_EXCP_ILLEGAL\s*=\s*(\d+)\s*,", header)
    require(illegal_match is not None, "missing branch illegal exception")
    illegal = illegal_match[1]
    db = numeric_macro(header, "IA64_PSR_DB", r"\(1ULL << (\d+)\)")
    suppression = re.search(r"(?m)^#define IA64_PSR_FAULT_SUPPRESS_MASK \\\s*\(([^\n]+)\)$", header)
    require(suppression is not None and
            re.fullmatch(r"IA64_PSR_\w+(?: \| IA64_PSR_\w+)*", suppression[1]),
            "unexpected branch suppression capture mask")
    mask = sum(1 << numeric_macro(header, name, r"\(1ULL << (\d+)\)")
               for name in suppression[1].split(" | "))
    ic = numeric_macro(header, "IA64_PSR_IC", r"\(1ULL << (\d+)\)")
    taken = numeric_macro(header, "IA64_NATIVE_TRAP_TAKEN", r"\(1U << (\d+)\)")
    size = numeric_macro(header, "IA64_BUNDLE_SIZE", r"(\d+)ULL")
    for name in ("ia64_gen_completed_direct_branch", "ia64_gen_complete_branch",
                 "ia64_gen_goto_completed"):
        digest = sha256(compact(definition(translator, name)).encode()).hexdigest()
        require(digest == SOURCE_PINS[name], f"changed direct branch completion {name}")
    opcode_table = compact(read(root, "target/ia64/decode/opcode.inc"))
    for opcode in ("BR_COND", "BR_INDIRECT", "BRL_COND", "BR_CEXIT", "BR_WEXIT", "BR_WTOP", "BR_CTOP", "BR_CLOOP"):
        require(f"IA64_OPCODE({opcode},BRANCH,false,UNKNOWN)" in opcode_table,
                f"changed {opcode} dispatch class")
    gen_branch = function(read(root, "target/ia64/translate/gen-branch.c"), "ia64_gen_branch")
    (_, _, dispatch), = switches(gen_branch)
    branches = cases(dispatch)
    direct = compact("""
        return ia64_gen_complete_branch(
            ctx, skip, &(IA64BranchCompletion) {
                .target_kind = IA64_BRANCH_TARGET_DIRECT,
                .direct_target = insn->address + op->displacement,
                .completed_ip = insn->address,
                .record_iipa = record_iipa,
                .track_psr_suppression = track_psr_suppression,
            });
    """)
    for opcode in ("BR_COND", "BRL_COND"):
        require(compact(branches[opcode]) == direct, f"changed {opcode} generator")
    indirect = compact("""
        {
            TCGv_i64 target = tcg_temp_new_i64();
            tcg_gen_andi_i64(target, cpu_br[op->target], IA64_IP_BUNDLE_MASK);
            return ia64_gen_complete_branch(
                ctx, skip, &(IA64BranchCompletion) {
                    .target_kind = IA64_BRANCH_TARGET_TCG,
                    .tcg_target = target,
                    .completed_ip = insn->address,
                    .record_iipa = record_iipa,
                    .track_psr_suppression = track_psr_suppression,
                });
        }
    """)
    require(compact(branches["BR_INDIRECT"]) == indirect, "changed indirect branch generator")
    recognize(translator, "ia64_gen_lookup_tcg_completed", """
        ia64_gen_note_successful_bundle(ctx, completed_ip, record_iipa,
                                        track_psr_suppression);
        ia64_gen_check_native_traps(ip, 0, completed_ip,
                                    ctx->restart.completion_slot,
                                    tcg_constant_i32(IA64_NATIVE_TRAP_TAKEN), 0,
                                    ia64_gen_native_trap_psr(ctx));
        ia64_gen_store_instruction_group_start(true);
        ia64_gen_save_fault_slot_from_ri();
        ia64_gen_clear_ri();
        tcg_gen_mov_i64(cpu_ip, ip);
        ia64_gen_lookup_or_exit(ctx);
    """)
    for opcode, digest in {
        "BR_CALL": "b2f3d0b82f6ab169f25504edf12e93824ae03b54a51b03f5e571933faa7dba5c",
        "BRL_CALL": "b2f3d0b82f6ab169f25504edf12e93824ae03b54a51b03f5e571933faa7dba5c",
        "BR_CALL_INDIRECT": "e235b0e5eac0b79b20a47d16bf526cfeb03ccbf26de776344dad86d53c0b2d4e",
        "BR_IA": "cf7ef362fd5cf4325204ae72c80613b3d5a6c26bb7a7004a2d646168cc4a8ec1",
        "BR_RET": "654738b58729576f3ddf185ff95b54d9a75ddc9fcfd814049b4e8666ae409dc2",
    }.items():
        require(f"IA64_OPCODE({opcode},BRANCH,false,UNKNOWN)" in opcode_table and
                sha256(compact(branches[opcode]).encode()).hexdigest() == digest,
                f"changed {opcode} current-IP completion")
    fixed(translator, "ia64_gen_lookup_current_completed",
          "9c9270e60b0d7e6e4d188085665c7c6b0db9fdfcaa2a06cd5257a7c1ed53fcca")
    expected_counted = "076a59e33147823aec7657c7b620faaf865202fac0c8f23c4a05bf3b1c8ab582"
    for opcode in ("BR_CEXIT", "BR_WEXIT", "BR_WTOP", "BR_CTOP"):
        require(sha256(compact(branches[opcode]).encode()).hexdigest() == expected_counted,
                f"changed {opcode} counted completion")
    require(sha256(compact(branches["BR_CLOOP"]).encode()).hexdigest() ==
            "aef43efd242e5725cee9c45b856bb64a11d527298379b680077d25c2ffb1dbd8",
            "changed BR_CLOOP ordinary and optimized emission")
    require("#define IA64_CLOOP_FILL_ST1_MAX IA64_COUNTED_SELF_BUDGET" in translator,
            "changed counted-loop helper budget")
    mask_header = compact(read(root, "include/qemu/bitops.h"))
    require("#defineMAKE_64BIT_MASK(shift,length)\\(((~0ULL)>>(64-(length)))<<(shift))"
            in mask_header, "changed direct-call NaT invalidation mask")
    fill_max = numeric_macro(translator, "IA64_COUNTED_SELF_BUDGET", r"(\d+)")
    stacked = numeric_macro(header, "IA64_STACKED_GR_BASE", r"(\d+)")
    require("#defineIA64_TCG_MO_RELEASE\\(TCG_BAR_STRL|TCG_MO_LD_ST|TCG_MO_ST_ST)"
            in compact(translator), "changed cloop fill release mask")
    order_header = read(root, "include/tcg/tcg-mo.h")
    release = 0
    for name in ("TCG_BAR_STRL", "TCG_MO_LD_ST", "TCG_MO_ST_ST"):
        match = re.search(rf"\b{name}[ \t]*=[ \t]*(0x[0-9a-f]+),", order_header)
        require(match is not None, f"missing generic TCG release bit {name}")
        release |= int(match[1], 16)
    require(re.search(r"\bIA64_AR_LC\s*=\s*65\s*,", header) is not None,
            "changed loop count register storage index")
    ri_shift = numeric_macro(header, "IA64_PSR_RI_SHIFT", r"(\d+)")
    ri_mask_shift = numeric_macro(header, "IA64_PSR_RI_MASK", r"\(3ULL << (\d+)\)")
    require(ri_shift == ri_mask_shift, "branch RI extraction and clear masks disagree")
    generic_translator = read(root, "accel/tcg/translator.c")
    recognize(generic_translator, "translator_use_goto_tb", """
        if (tb_cflags(db->tb) & CF_NO_GOTO_TB) {
            return false;
        }
        return translator_is_same_page(db, dest);
    """)
    recognize(generic_translator, "translator_is_same_page", """
        return ((addr ^ db->pc_first) & TARGET_PAGE_MASK) == 0;
    """)
    tcg = read(root, "tcg/tcg-op.c")
    for name, digest in {
        "tcg_gen_subi_i64": "de0cfd87d31325ecc7c1d7744823aeccc5bedf649ce06df0a3a5983c5b362a48",
        "tcg_gen_addi_i64": "2c11242e53180bb106a8016d3ff04091637cb970c497b4c551635655b0d10f37",
        "tcg_gen_add_i64": "ed66ba29c6e2c5fd54351c37214b289376036272e5092f85581cb190eb7ae482",
        "tcg_gen_br": "8ce90ce743d5701ad9e6cebece77ab709384f526cf45e40ed779fffc20f67eb1",
        "tcg_gen_mb": "51501112619db7f3bb98c75582e11b566307780d307257c8a725c5df64574f81",
        "tcg_gen_brcond_i32": "a237c8b5baf238ae1a881231ef4ead3377c7835b2b7b6969b36ada1255729fab",
        "tcg_gen_brcondi_i32": "297f55d0ccb1d80e7221828feaaabf7fed0d4f9522307dec858b21757e0b8dc7",
        "tcg_gen_op4ii_i32": "16e430da500247e4f32b5fbd5f6c0f5ae3375e80a71272ce92e609fd4d3fd464",
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_extrl_i64_i32": "4a960f914f7cd09d577bdae85973d7f4409bfaf1c4d847d25c2b84523841b520",
        "tcg_gen_shri_i64": "183bd64646682ceb96ed1e4fdb30049bedc77154e35a54a39a7235b8728711e4",
        "tcg_gen_shli_i64": "3bd6729e8ab872b3a256d4e6c7e76d539ca69e8d0b8236cbad593b90c58b906f",
    }.items():
        fixed(tcg, name, digest)
    page = numeric_macro(read(root, "target/ia64/cpu-param.h"), "TARGET_PAGE_BITS", r"(\d+)")
    proof = "\n".join((HERE / name).read_text(encoding="utf-8")
                      for name in ("ChainEmission.lean.inc", "DirectEmission.lean.inc",
                                   "IndirectEmission.lean.inc", "PreparedEmission.lean.inc",
                                   "SelectedEmission.lean.inc", "CountedEmission.lean.inc",
                                   "CloopEmission.lean.inc", "CurrentEmission.lean.inc", "CallEmission.lean.inc",
                                   "BundlePublication.lean.inc"))
    bookkeeping = HERE.parent / "SlotControl" / "GenericBookkeeping.lean.inc"
    tail = generic_tail.generate(root, extra_helpers=("br_cexit", "br_wexit", "br_wtop", "br_ctop", "cloop_fill_st1",
                                                     "br_ia", "br_ret_rse", "br_call_rse", *CHECK_ALAT_HELPERS, *CHECK_SPEC_HELPERS, *FP_STATUS_HELPERS, *TLB_PURGE_HELPERS, *TLB_INSERT_HELPERS, *SYSTEM_TERMINAL_HELPERS))
    return "\n".join((tail, bookkeeping.read_text(encoding="utf-8"),
                      proof.replace("@PAGE_BITS@", str(page)).replace("@RI_SHIFT@", str(ri_shift))
                      .replace("@IC_SHIFT@", str(ic)).replace("@TAKEN_SHIFT@", str(taken))
                      .replace("@BUNDLE_SIZE@", str(size)).replace("@LB_SHIFT@", str(lb))
                      .replace("@ILLEGAL@", illegal).replace("@DB_SHIFT@", str(db))
                      .replace("@SUPPRESS_MASK@", str(mask)).replace("@FILL_MAX@", str(fill_max))
                      .replace("@STACKED_BASE@", str(stacked)).replace("@RELEASE_MASK@", str(release)),
                      generate_checked_alat(root), generate_checked_spec(root),
                      generate_fp_status(root), generate_fpsr_effects(root), generate_tlb_purge(root), generate_system_terminal(root),
                      generate_tlb_insert(root)))
