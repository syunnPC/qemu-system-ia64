# SPDX-License-Identifier: GPL-2.0-or-later
"""Source projections for PAL dispatch, firmware and RSE continuation."""

from pathlib import Path
import re

from Decode.check import expression, get_match, uncomment
from Functions.source import (
    CPU, PAL, RSE, SYSTEM, TCG_HELPERS, check_definition, compact, function,
)

HERE = Path(__file__).resolve().parent
PAL_HELPER = "target/ia64/helper/helper-pal.c"
TCG_SYSTEM = "target/ia64/translate/gen-system.c"
TCG_BRANCH = "target/ia64/translate/gen-branch.c"
TRANSLATOR = "target/ia64/translate/translate.c"
PAL_STUB = "roms/ia64-firmware/entry.S"
DECODER = "target/ia64/decode/decode.c"
NATIVE_TRAP = "target/ia64/arch/exception.c"
TRAP_HELPER = "target/ia64/helper/helper-exception.c"


def pal_model(sources):
    pal = sources[PAL]
    cpu = sources[CPU]
    check_definition(pal, "pal_halt_valid_io_size", "bool", "uint64_t io_size",
                     "return io_size == 1 || io_size == 2 || io_size == 4 || io_size == 8;")
    check_definition(pal, "pal_reserved_args_are_zero", "bool", "CPUIA64State *env",
                     "return env->gr[IA64_PAL_GR_ARG1] == 0 && env->gr[IA64_PAL_GR_ARG2] == 0 &&"
                     "env->gr[IA64_PAL_GR_ARG3] == 0;")
    check_definition(pal, "pal_not_implemented", "void", "CPUIA64State *env", """
        env->gr[IA64_PAL_GR_STATUS] = PAL_STATUS_NOT_IMPLEMENTED;
        env->gr[IA64_PAL_GR_RESULT1] = 0;
        env->gr[IA64_PAL_GR_RESULT2] = 0;
        env->gr[IA64_PAL_GR_RESULT3] = 0;
        """)

    status_results = """
        env->gr[IA64_PAL_GR_RESULT1] = 0;
        env->gr[IA64_PAL_GR_RESULT2] = 0;
        env->gr[IA64_PAL_GR_RESULT3] = 0;
        """
    check_definition(pal, "pal_mc_drain", "void", "CPUIA64State *env", """
        env->gr[IA64_PAL_GR_STATUS] = pal_reserved_args_are_zero(env)
                                      ? PAL_STATUS_SUCCESS : PAL_STATUS_INVALID_ARGUMENT;
        """ + status_results)
    check_definition(pal, "pal_cache_init", "void", "CPUIA64State *env", """
        uint64_t level = env->gr[IA64_PAL_GR_ARG1];
        uint64_t cache_type = env->gr[IA64_PAL_GR_ARG2];
        uint64_t restrict_side_effects = env->gr[IA64_PAL_GR_ARG3];
        if (level != UINT64_MAX && (level >= 3 || cache_type < 1 ||
                                    cache_type > 3 || restrict_side_effects > 1)) {
            env->gr[IA64_PAL_GR_STATUS] = PAL_STATUS_INVALID_ARGUMENT;
        } else {
            env->gr[IA64_PAL_GR_STATUS] = PAL_STATUS_SUCCESS;
        }
        """ + status_results)
    check_definition(sources[RSE], "ia64_gr_nat_get", "bool", "const CPUIA64State *env, uint32_t reg",
                     """
         if (reg == 0) { return false; }
         return (env->nat[reg / 64] >> (reg % 64)) & 1;
         """)
    check_definition(sources[RSE], "ia64_gr_nat_set", "void",
                     "CPUIA64State *env, uint32_t reg, bool nat", """
         if (reg == 0) { return; }
         if (nat) { env->nat[reg / 64] |= (1ULL << (reg % 64)); }
         else { env->nat[reg / 64] &= ~(1ULL << (reg % 64)); }
         """)
    get_match(r"uint64_t nat\[2\];", cpu, "GR backing NaT bitmap")
    get_match(r"uint64_t gr\[IA64_GR_COUNT\];", cpu, "GR backing array")
    for suffix, value in zip(("INDEX", "ARG1", "ARG2", "ARG3"), range(28, 32), strict=True):
        get_match(rf"\bIA64_PAL_GR_{suffix}\s*=\s*{value},", cpu, "PAL argument register")
    for n, suffix in enumerate(("STATUS", "RESULT1", "RESULT2", "RESULT3")):
        get_match(rf"\bIA64_PAL_GR_{suffix}\s*=\s*IA64_GR_RETURN{n},", cpu, "PAL result register")
        get_match(rf"\bIA64_GR_RETURN{n}\s*=\s*{8+n},", cpu, "PAL result register number")

    dispatch = compact(function(pal, "ia64_pal_dispatch", "uint32_t", "CPUIA64State *env, uintptr_t ra"))
    before, cases, after = get_match(r"(.*)switch\(index\)\{(.*)default:pal_not_implemented\(env\);break;\}(.*)",
                                    dispatch, "PAL dispatch", full=True).groups()
    expected_before = """
        uint64_t index = env->gr[IA64_PAL_GR_INDEX];
        uint32_t flags = 0;
        trace_ia64_pal_call(env_cpu(env)->cpu_index, index,
                            env->gr[IA64_PAL_GR_ARG1], env->gr[IA64_PAL_GR_ARG2],
                            env->gr[IA64_PAL_GR_ARG3]);
        if (ia64_env_cpu_class(env)->model == IA64_CPU_MODEL_MERCED &&
            (index == PAL_LOGICAL_TO_PHYSICAL || index == PAL_CACHE_SHARED_INFO ||
             index == PAL_BRAND_INFO)) { pal_not_implemented(env); goto complete_call; }
    """
    expected_after = """
        if (flags & IA64_PAL_DISPATCH_RESUMED) { return flags; }
        complete_call:
        for (uint32_t reg = IA64_PAL_GR_STATUS; reg <= IA64_PAL_GR_RESULT3; reg++) {
            ia64_gr_nat_set(env, reg, false);
        }
        if (index & 0x100) { ia64_rse_pop_return_frame(env, env->ar_pfs); }
        trace_ia64_pal_return(env_cpu(env)->cpu_index, index,
                              (int64_t)env->gr[IA64_PAL_GR_STATUS],
                              env->gr[IA64_PAL_GR_RESULT1], flags);
        return flags;
    """
    if before != compact(expected_before) or after != compact(expected_after):
        raise ValueError("unrecognized PAL dispatch entry or completion")
    case_pattern = (r"case(PAL_\w+):"
                    r"(?:pal_\w+\(env(?:,ra)?\);|"
                    r"if\(pal_\w+\(env\)\)\{flags\|=IA64_PAL_DISPATCH_\w+;\})break;")
    get_match(rf"(?:{case_pattern})+", cases, "PAL explicit cases", full=True)
    indices = re.findall(case_pattern, cases)
    precheck = {"PAL_LOGICAL_TO_PHYSICAL", "PAL_CACHE_SHARED_INFO", "PAL_BRAND_INFO"}
    if not precheck.issubset(indices):
        raise ValueError("PAL model gate indices must be explicit dispatch cases")
    constants = dict(re.findall(r"(?m)^#define (PAL_\w+) +([^\n]+)", pal))

    for name, index, method in (("PAL_CACHE_INIT", 3, "pal_cache_init"),
                                ("PAL_MC_DRAIN", 22, "pal_mc_drain")):
        if int(constants[name].strip(), 0) != index or f"case{name}:{method}(env);break;" not in cases:
            raise ValueError(f"unexpected dispatch for {name}")
    statuses = {name: str(int(constants[name].strip().removeprefix("(").removesuffix(")"), 0))
                for name in ("PAL_STATUS_NOT_IMPLEMENTED", "PAL_STATUS_SUCCESS", "PAL_STATUS_INVALID_ARGUMENT")}
    case_values = [int(constants[index].strip(), 0) for index in indices]
    if len(case_values) != len(set(case_values)):
        raise ValueError("PAL has duplicate dispatch values")
    lift = (HERE / "PalLift.lean.inc").read_text(encoding="utf-8")
    for name, status in statuses.items():
        lift = lift.replace(f"@{name}@", f"({status} : Word)")
    return lift.replace("@PAL_DISPATCH_CASES@", "[" + ", ".join(map(str, case_values)) + "] : List Word")


def pal_portal(root, values):
    paths = (PAL_HELPER, TCG_HELPERS, TCG_SYSTEM, TCG_BRANCH, TRANSLATOR, PAL_STUB,
             DECODER, NATIVE_TRAP, TRAP_HELPER)
    sources = {path: uncomment((root / path).read_text(encoding="utf-8")) for path in paths}
    check_definition(sources[PAL_HELPER], "helper_pal_dispatch", "uint32_t", "CPUIA64State *env",
                     "return ia64_pal_dispatch(env, GETPC());")
    get_match(r"^DEF_HELPER_1\(pal_dispatch, i32, env\)$", sources[TCG_HELPERS],
              "PAL helper ABI")
    get_match(r"^pal_proc_entry:\s*break.m 0x100000\s*;;\s*br.many b0\s*;;\s*"
              r"\.endp pal_proc_entry", sources[PAL_STUB], "static PAL firmware trampoline")

    def match_fragment(path, context, expected):
        if compact(expected) not in compact(sources[path]):
            raise ValueError(f"unrecognized PAL continuation in {context}")

    match_fragment(TCG_SYSTEM, "PAL BREAK and flags", """
        } else if (op->immediate == 0x100001) {
            gen_helper_fpswa_dispatch(tcg_env);
        } else if ((op->immediate & 0x100000) &&
                   ia64_is_pal_proc_break(ctx->env, insn->address)) {
            TCGv_i32 flags = tcg_temp_new_i32();
            TCGv_i32 resumed = tcg_temp_new_i32();
            TCGLabel *no_exit = gen_new_label();
            TCGLabel *resumed_exit = gen_new_label();
            gen_helper_pal_dispatch(flags, tcg_env);
            tcg_gen_andi_i32(resumed, flags, IA64_PAL_DISPATCH_RESUMED);
            tcg_gen_brcondi_i32(TCG_COND_NE, resumed, 0, resumed_exit);
            tcg_gen_andi_i32(flags, flags, IA64_PAL_DISPATCH_HALTED | IA64_PAL_DISPATCH_EXIT_TB);
            tcg_gen_brcondi_i32(TCG_COND_EQ, flags, 0, no_exit);
            ia64_gen_exit_to_completed(ctx, next_ip, insn->address, record_iipa, track_psr_suppression);
            gen_set_label(resumed_exit);
            tcg_gen_exit_tb(NULL, 0);
            gen_set_label(no_exit);
        } else {
        """)
    check_definition(sources[TRANSLATOR], "ia64_instruction_address_matches_physical_entry",
                     "bool", "CPUIA64State *env, uint64_t address, uint64_t entry_pa", """
        const IA64TlbEntry *entry;
        uint64_t pa;
        uint8_t perm;
        uint32_t rid;
        if (!(env->psr & IA64_PSR_IT)) { return address == entry_pa; }
        if (ia64_firmware_identity_pa(env, address, &pa)) { return pa == entry_pa; }
        rid = ia64_region_rid(env, address);
        entry = ia64_tlb_find_cached(env, address, rid, true);
        if (entry) {
            ia64_tlb_entry_translate(entry, address, ia64_psr_cpl(env->psr), &pa, &perm);
        }
        if (entry && (perm & IA64_TLB_X)) { return pa == entry_pa; }
        return false;
        """)
    check_definition(sources[TRANSLATOR], "ia64_is_pal_proc_break", "bool",
                     "CPUIA64State *env, uint64_t address", """
        IA64CPU *cpu = env_archcpu(env);
        uint64_t pal_proc_entry_pa = cpu->boot_info_valid
                                     ? cpu->boot_info.pal_entry
                                     : IA64_FW_IDENTITY_BASE + 0x60;
        if (ia64_instruction_address_matches_physical_entry(env, address, pal_proc_entry_pa)) {
            return true;
        }
        return env->pal.pal_proc_copy_valid &&
           ia64_instruction_address_matches_physical_entry(env, address, env->pal.pal_proc_copy_addr);
        """)
    check_definition(sources[TRANSLATOR], "ia64_is_firmware_debug_break", "bool",
                     "CPUIA64State *env, uint64_t address, uint64_t imm", """
        if (imm == 0x100002) {
            return address >= IA64_FIRMWARE_IVT_BASE && address < IA64_FIRMWARE_IVT_BASE + 0x8000;
        }
        if (imm == 0x100003 || imm == 0x100004) { return ia64_firmware_contains(env, address); }
        return false;
        """)
    match_fragment(DECODER, "M-unit BREAK", """
        if (ia64_is_m_break(raw)) {
            Ia64Instruction insn = ia64_base_insn(IA64_OP_BREAK, unit, raw, address, slot);
            insn.operands.decoder.imm = ia64_immu21(raw);
            return insn;
        }
        """)
    match_fragment(DECODER, "B-unit indirect branch", """
        if (unit == IA64_UNIT_B && ia64_b_op(raw) == 0 && ia64_bits(raw, 27, 6) == 0x20) {
            const uint64_t btype = ia64_bits(raw, 6, 3);
            if (btype == 0 || (btype == 1 && ia64_bits(raw, 0, 6) == 0)) {
                Ia64Instruction insn =
                    ia64_base_insn(btype == 0 ? IA64_OP_BR_INDIRECT : IA64_OP_BR_IA,
                                   unit, raw, address, slot);
                insn.operands.decoder.b2 = ia64_bits(raw, 13, 3);
                return insn;
            }
        }
        """)
    match_fragment(TCG_BRANCH, "indirect branch", """
        case IA64_OP_BR_INDIRECT: {
            TCGv_i64 target = tcg_temp_new_i64();
            tcg_gen_andi_i64(target, cpu_br[op->target], IA64_IP_BUNDLE_MASK);
            return ia64_gen_complete_branch(
                ctx, skip,
                &(IA64BranchCompletion) {
                    .target_kind = IA64_BRANCH_TARGET_TCG,
                    .tcg_target = target,
                    .completed_ip = insn->address,
                    .record_iipa = record_iipa,
                    .track_psr_suppression = track_psr_suppression,
                });
        }
        """)
    match_fragment(TRANSLATOR, "indirect branch completion call", """
        case IA64_BRANCH_TARGET_TCG:
            ia64_gen_lookup_tcg_completed(ctx, completion->tcg_target, completion->completed_ip,
                                         completion->record_iipa, completion->track_psr_suppression);
            break;
        """)
    check_definition(sources[TRANSLATOR], "ia64_gen_lookup_tcg_completed", "void",
                     "DisasContext *ctx, TCGv_i64 ip, uint64_t completed_ip, bool record_iipa,"
                     "bool track_psr_suppression", """
        ia64_gen_note_successful_bundle(ctx, completed_ip, record_iipa, track_psr_suppression);
        ia64_gen_check_native_traps(ip, 0, completed_ip, ctx->restart.completion_slot,
                                   tcg_constant_i32(IA64_NATIVE_TRAP_TAKEN), 0,
                                   ia64_gen_native_trap_psr(ctx));
        ia64_gen_store_instruction_group_start(true);
        ia64_gen_save_fault_slot_from_ri();
        ia64_gen_clear_ri();
        tcg_gen_mov_i64(cpu_ip, ip);
        ia64_gen_lookup_or_exit(ctx);
        """)
    check_definition(sources[TRANSLATOR], "ia64_gen_clear_ri", "void", "void",
                     "tcg_gen_andi_i64(cpu_psr, cpu_psr, ~IA64_PSR_RI_MASK);")

    check_definition(sources[TRAP_HELPER], "helper_check_native_traps", "void",
                     "CPUIA64State *env, uint64_t target_ip, uint64_t source_ip, uint32_t slots,"
                     "uint32_t conditions, uint64_t base_isr, uint64_t trap_psr",
                     "ia64_check_native_traps(env, target_ip, source_ip, slots, conditions, base_isr, trap_psr);")
    match_fragment(TRANSLATOR, "native trap TCG ABI", """
        gen_helper_check_native_traps(tcg_env, target_ip, tcg_constant_i64(source_ip),
            tcg_constant_i32(IA64_NATIVE_TRAP_SLOTS(target_slot, source_slot)),
            conditions, tcg_constant_i64(base_isr), trap_psr);
        """)
    trap_prefix = """
        uint32_t target_slot = slots & 3;
        uint32_t source_slot = (slots >> 2) & 3;
        uint64_t code = base_isr;
        IA64Exception trap;
        bool unimplemented = trap_psr & IA64_PSR_IT
                                 ? !ia64_va_is_implemented(env, target_ip)
                                 : !ia64_pa_is_implemented(env, target_ip);
        if (unimplemented) { code |= IA64_ISR_CODE_UI; }
        if ((conditions & IA64_NATIVE_TRAP_FP) != 0) { code |= IA64_ISR_CODE_FP; }
        if ((conditions & IA64_NATIVE_TRAP_LOWER) != 0 && (trap_psr & IA64_PSR_LP) != 0) {
            code |= IA64_ISR_CODE_LP;
        }
        if ((conditions & IA64_NATIVE_TRAP_TAKEN) != 0 && (trap_psr & IA64_PSR_TB) != 0) {
            code |= IA64_ISR_CODE_TB;
        }
        if ((trap_psr & IA64_PSR_SS) != 0) { code |= IA64_ISR_CODE_SS; }
        if (code == 0) { return; }
        """
    native_trap = function(sources[NATIVE_TRAP], "ia64_check_native_traps", "void",
                           "CPUIA64State *env, uint64_t target_ip, uint64_t source_ip, uint32_t slots,"
                           "uint32_t conditions, uint64_t base_isr, uint64_t trap_psr")
    if not compact(native_trap).startswith(compact(trap_prefix)):
        raise ValueError("unrecognized normal branch native trap check")
    native_flags = (values["IA64_NATIVE_TRAP_TAKEN"], values["IA64_NATIVE_TRAP_FP"],
                    values["IA64_NATIVE_TRAP_LOWER"])
    if tuple(map(compact, native_flags)) != ("(1U<<0)", "(1U<<2)", "(1U<<1)"):
        raise ValueError("branch trap check condition masks changed")
    suppression = function(uncomment((root / SYSTEM).read_text(encoding="utf-8")),
                           "ia64_system_clear_psr_fault_suppression", "void", "CPUIA64State *env")
    if not compact(suppression).startswith(compact("""
        uint64_t old_mask = env->exception_state.psr_suppression_before_insn &
                            IA64_PSR_FAULT_SUPPRESS_MASK;
        uint64_t clear_mask = env->psr & old_mask;
        if (clear_mask) { ia64_set_psr(env, env->psr & ~clear_mask); }
        """)):
        raise ValueError("unrecognized PSR suppression retirement")
    if compact(values["IA64_PSR_IT"]) != "(1ULL<<36)":
        raise ValueError("unexpected PAL instruction translation selector")
    flag_bits = {}
    for flag in ("HALTED", "EXIT_TB", "RESUMED"):
        flag_bits[flag] = int(get_match(r"\(1U << ([0-9]+)\)",
                                       values[f"IA64_PAL_DISPATCH_{flag}"].strip(),
                                       f"PAL {flag} dispatch flag", full=True)[1])
    if any(bit >= 32 for bit in flag_bits.values()):
        raise ValueError("unrecognized PAL dispatch flag width")
    template = (HERE / "PalProcedure.lean.inc").read_text(encoding="utf-8")
    procedures = "\n".join(template.replace("@INDEX@", str(i)) for i in (44, 45, 48, 49, 50, 51))
    substitutions = {
        "PSR_IT_BIT": "36",
        "TLB_X": values["IA64_TLB_X"].strip(),
        "RESUMED": str(1 << flag_bits["RESUMED"]),
        "EXIT_FLAGS": str((1 << flag_bits["HALTED"]) | (1 << flag_bits["EXIT_TB"])),
        "PROCEDURE_THEOREMS": procedures,
        "PSR_RI_MASK": expression(values["IA64_PSR_RI_MASK"], {}),
        "PSR_TB": expression(values["IA64_PSR_TB"], {}),
        "PSR_SS": expression(values["IA64_PSR_SS"], {}),
    }
    lift = (HERE / "PalPortal.lean.inc").read_text(encoding="utf-8")
    return re.sub(r"@([^@]+)@", lambda match: substitutions[match[1]], lift)

def stacked_pal_model(sources):
    rse = sources[RSE]
    check_definition(rse, "ia64_rse_pop_return_frame", "void", "CPUIA64State *env, uint64_t pfs", """
        env->ar_ec = (pfs & IA64_PFS_PEC_MASK) >> IA64_PFS_PEC_SHIFT;
        ia64_rse_return_to_frame(env, pfs & IA64_PFS_PFM_MASK,
                                 (pfs & IA64_CFM_SOL_MASK) >> IA64_CFM_SOL_SHIFT);
        """)
    check_definition(rse, "ia64_rse_preserve_frame", "void",
                     "CPUIA64State *env, uint32_t nregs", """
        uint32_t nats;
        if (nregs == 0) { return; }
        nats = ia64_rse_nat_words_grow(env->ar_bsp, nregs);
        env->rse.rse_bol = ia64_rse_wrap_phys(env->rse.rse_bol + nregs);
        env->ar_bsp += (uint64_t)(nregs + nats) * 8;
        env->rse.rse_dirty += nregs;
        env->rse.rse_dirty_nat += nats;
        """)
    def require_fragment(body, expected, context):
        if compact(expected) not in compact(body):
            raise ValueError(f"unrecognized resident RSE update in {context}")

    call = function(rse, "ia64_rse_br_call", "void",
                    "CPUIA64State *env, uint32_t b_reg, uint64_t next_ip, uint64_t target")
    require_fragment(call, """
        uint32_t old_sof = env->cfm_sof;
        uint32_t sol = env->cfm_sol;
        uint32_t outputs = old_sof > sol ? old_sof - sol : 0;
        bool move_outputs = env->cfm_rrb_gr == 0;
        ia64_rse_sync_frame_out(env);
        ia64_rse_preserve_frame(env, sol);
        """, "call preserved partition")
    require_fragment(call, "env->cfm_sof = outputs; env->cfm_sol = 0;", "call output count")
    ret = function(rse, "ia64_rse_return_to_frame", "void",
                   "CPUIA64State *env, uint64_t pfm, uint32_t preserved")
    require_fragment(ret, """
        uint32_t old_sof = env->cfm_sof;
        uint32_t new_sof = pfm & IA64_CFM_SOF_MASK;
        """, "caller frame size")
    require_fragment(ret, "int32_t growth = (int32_t)new_sof - (int32_t)preserved - (int32_t)old_sof;",
                     "restored frame growth")
    require_fragment(ret, """
        ia64_rse_restore_frame(env, preserved, growth, old_sof);
        ia64_rse_sync_frame_in(env);
        ia64_rse_invalidate_stacked_alat(env);
        ia64_rse_complete_frame_loads(env, 0);
        """, "frame restore continuation")
    restore = function(rse, "ia64_rse_restore_frame", "void",
                       "CPUIA64State *env, uint32_t preserved, int32_t growth, uint32_t old_sof")
    require_fragment(restore, "if (growth > env->rse.rse_invalid + env->rse.rse_clean) {",
                     "invalid saved frame")
    require_fragment(restore, "if (growth > env->rse.rse_invalid) {",
                     "consumption of clean partition")
    require_fragment(restore, """
        } else { env->rse.rse_invalid -= growth; }
        missing = (int32_t)preserved - env->rse.rse_dirty;
        missing_nats = preserved_nats - env->rse.rse_dirty_nat;
        if (missing <= 0) {
            env->rse.rse_dirty -= preserved;
            env->rse.rse_dirty_nat -= preserved_nats;
            return;
        }
        """, "dirty resident return")
    fills = function(rse, "ia64_rse_complete_frame_loads", "void",
                     "CPUIA64State *env, uintptr_t ra")
    require_fragment(fills, "if (env->rse.rse_dirty >= 0 && env->rse.rse_dirty_nat >= 0) { return; }",
                     "initial mandatory-fill guard")
    return (HERE / "PalStacked.lean.inc").read_text(encoding="utf-8")
