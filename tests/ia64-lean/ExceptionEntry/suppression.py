# SPDX-License-Identifier: GPL-2.0-or-later
"""Check PSR suppression clearing, including the generated helper edge."""

import argparse
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from ExceptionEntry import check
from Llvm.guard import run_lean
from Integer.check import require

SYSTEM = "target/ia64/arch/system.c"
TRANSLATOR = "target/ia64/translate/translate.c"


def generate(root, system_source=None):
    def read(name):
        return check.uncomment((root / name).read_text(encoding="utf-8"))

    source = read(SYSTEM) if system_source is None else check.uncomment(system_source)
    translator = read(TRANSLATOR)
    header = read("target/ia64/cpu.h")
    terms = check.Terms(header)
    check.expect(check.body(read("target/ia64/helper/helper-system.c"), "helper_clear_psr_fault_suppression"),
                 "ia64_system_clear_psr_fault_suppression(env);", "suppression helper dispatch")
    check.expect(
        check.body(translator, "ia64_gen_note_successful_bundle"),
        "tcg_gen_ld_i64(suppression,tcg_env,offsetof(CPUIA64State,exception_state.psr_suppression_before_insn));"
        "tcg_gen_brcondi_i64(TCG_COND_EQ,suppression,0,l_no_suppression);"
        "gen_helper_clear_psr_fault_suppression(tcg_env);gen_set_label(l_no_suppression);",
        "completed slot suppression helper edge", full=False,
    )
    check.expect(
        check.body(translator, "ia64_tr_translate_insn"),
        "if(ia64_gen_insn(ctx,&insn,record_iipa&&track_iipa_for_insn)){"
        "db->is_jmp=DISAS_NORETURN;return;}"
        "ia64_gen_check_sequential_native_traps(&insn,skip_x_slot);"
        "ctx->restart.native_trap_saved_psr=false;",
        "completion trap reads the live PSR after the scalar body", full=False,
    )
    check.expect(
        check.body(translator, "ia64_tr_translate_insn"),
        "if(ctx->restart.track_psr_suppression){"
        "ia64_gen_store_instruction_group_start(ctx->restart.instruction_group_start);"
        "ia64_gen_save_fault_slot_for_exit(ctx);ia64_gen_lookup_or_exit(ctx);"
        "db->is_jmp=DISAS_NORETURN;return;}",
        "tracked suppression forces native restart lookup", full=False,
    )
    mask, clear, next_psr, flush, snapshot = check.get_match(
        r"uint64_told_mask=([^;]+);uint64_tclear_mask=([^;]+);"
        r"if\(clear_mask\)\{ia64_set_psr\(env,([^;]+)\);\}"
        r"if\(old_mask&([^;]+)\)\{ia64_flush_suppressed_tlb\(env\);\}"
        r"env->exception_state\.psr_suppression_before_insn=([^;]+);",
        check.body(source, "ia64_system_clear_psr_fault_suppression"), "suppression clearing effects", full=True,
    ).groups()
    changed, ic, interrupt, isa, enabled, bank, notify = check.get_match(
        r"uint64_tchanged=([^;]+);"
        r"if\(changed&(IA64_PSR_\w+)\)\{env->exception_state\.psr_ic_inflight=true;\}"
        r"if\(!\(value&(IA64_PSR_\w+)\)\|\|\(value&(IA64_PSR_\w+)\)\)"
        r"\{env->exception_state\.psr_i_deferred=false;\}"
        r"elseif\(\(changed&(IA64_PSR_\w+)\)&&env->exception_state\.psr_ic_inflight\)"
        r"\{env->exception_state\.psr_i_deferred=true;\}"
        r"if\(changed&(IA64_PSR_\w+)\)\{ia64_swap_banked_gr\(env\);\}"
        r"env->psr=value;"
        r"if\(changed&([^;]+)\)\{ia64_sapic_update_interrupt\(env\);\}",
        check.body(source, "ia64_set_psr"), "set-PSR in-flight, deferred and external effects", full=True,
    ).groups()
    replace = {"env->psr": "psr", "env->exception_state.psr_suppression_before_insn": "latched",
               "old_mask": "oldMask", "clear_mask": "clearMask", "value": "value"}
    # Keep the configured C unsigned word width explicit for BVDecide.
    def word(expr):
        return terms.word(expr, replace).replace(" : Word)", " : BitVec 64)")

    def bit(name):
        return terms.constant(name).replace(" : Word)", " : BitVec 64)")

    return f"""
def cSetPsr (x : SuppressionState) (value : BitVec 64) :
    SuppressionState × Bool × Bool :=
  let psr := x.psr
  let changed := {word(changed)}
  let inFlight := if changed &&& {bit(ic)} != 0 then true else x.inFlight
  let deferred :=
    if value &&& {bit(interrupt)} == 0 || value &&& {bit(isa)} != 0 then false
    else if changed &&& {bit(enabled)} != 0 && inFlight then true else x.deferred
  ({{ x with psr := value, inFlight := inFlight, deferred := deferred }},
    changed &&& {bit(bank)} != 0, changed &&& {word(notify)} != 0)

def cClear (x : SuppressionState) : SuppressionResult :=
  let psr := x.psr
  let latched := x.snapshot
  let oldMask := {word(mask)}
  let clearMask := {word(clear)}
  let (state, banks, irq) := if clearMask != 0 then cSetPsr x {word(next_psr)}
    else (x, false, false)
  ⟨{{ state with snapshot := {word(snapshot)} }}, oldMask &&& {word(flush)} != 0, banks, irq⟩
"""


def program(root, source=None):
    spec = (HERE / "Suppression.lean.inc").read_text(encoding="utf-8")
    return spec.replace("-- SOURCE", generate(root, source), 1)


def mutation_check(root):
    source = (root / SYSTEM).read_text(encoding="utf-8")
    target = "if (old_mask & (IA64_PSR_DA | IA64_PSR_IA))"
    require(source.count(target) == 1, "missing suppression flush mutation target")
    mutant = program(root, source.replace(target, "if (old_mask & IA64_PSR_IA)"))
    result = run_lean(mutant)
    require(result.returncode != 0 and "counterexample" in result.stdout,
            "Lean did not refute dropping the PSR.da flush request:\n" + result.stdout + result.stderr)
    print("IA-64 suppression: Lean refuted omitting the data-access invalidation request")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--mutation-test", action="store_true")
    args = parser.parse_args()
    lean = program(check.ROOT)
    if args.emit_lean is not None:
        args.emit_lean.write_text(lean, encoding="utf-8")
        return
    result = run_lean(lean)
    require(result.returncode == 0, result.stdout + result.stderr)
    print("IA-64 suppression: next PSR, snapshot, deferral and invalidation request projections passed")
    if args.mutation_test:
        mutation_check(check.ROOT)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from None
