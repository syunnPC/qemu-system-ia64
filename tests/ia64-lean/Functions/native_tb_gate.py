# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the ordinary IA-64 slot-loop and generic TCG bundle-loop gates."""

import re

from Integer.check import compact, require
from SlotControl import check
from SlotControl.reify import function


def generate(root):
    translator = check.load(root, "target/ia64/translate/translate.c")
    body = compact(function(translator, "ia64_tr_translate_insn"))
    for fragment in (
        "ctx->restart.exit_after_bundle=false;db->pc_next=bundle_ip+16;",
        "for(slot=ctx->restart.start_slot;slot<3;++slot){",
        "if(skip_x_slot&&slot==2){continue;}",
        "if(ia64_gen_insn(ctx,&insn,record_iipa&&track_iipa_for_insn)){"
        "db->is_jmp=DISAS_NORETURN;return;}",
        "if(ctx->restart.track_psr_suppression){ia64_gen_store_instruction_group_start("
        "ctx->restart.instruction_group_start);ia64_gen_save_fault_slot_for_exit(ctx);"
        "ia64_gen_lookup_or_exit(ctx);db->is_jmp=DISAS_NORETURN;return;}",
        "ctx->restart.next_instruction_group_start=stop_after;",
        "ctx->restart.instruction_group_start=ctx->restart.next_instruction_group_start;",
        "ctx->restart.start_slot=0;",
        "if(ctx->restart.exit_after_bundle){db->is_jmp=IA64_DISAS_EXIT;}"
        "elseif(!translator_is_same_page(db,db->pc_next)){db->is_jmp=DISAS_TOO_MANY;}",
    ):
        require(fragment in body, "changed native slot-to-bundle continuation")

    setup = compact(function(translator, "ia64_tr_init_disas_context"))
    require("if(flags&IA64_TB_FLAG_IRQ_DEFER){ctx->base.max_insns=1;}" in setup,
            "changed native deferred-interrupt cap")

    shared = check.load(root, "accel/tcg/translator.c")
    require(compact(function(shared, "translator_is_same_page")) ==
            "return((addr^db->pc_first)&TARGET_PAGE_MASK)==0;", "changed TB page comparison")
    loop = compact(function(shared, "translator_loop"))
    for fragment in (
        "db->pc_first=pc;db->pc_next=pc;db->is_jmp=DISAS_NEXT;"
        "db->num_insns=0;db->max_insns=*max_insns;",
        "*max_insns=++db->num_insns;ops->insn_start(db,cpu);",
        "if(db->is_jmp!=DISAS_NEXT){break;}"
        "if(tcg_op_buf_full()||db->num_insns>=db->max_insns){db->is_jmp=DISAS_TOO_MANY;break;}",
    ):
        require(fragment in loop, "changed generic TCG translation budget or continuation")

    params = check.load(root, "target/ia64/cpu-param.h")
    page = re.search(r"(?m)^#define TARGET_PAGE_BITS\s+([0-9]+)$", params)
    require(page is not None, "missing fixed IA-64 page width")
    page_mask = check.load(root, "include/exec/target_page.h")
    require("#defineTARGET_PAGE_MASK((TARGET_PAGE_TYPE)-1<<TARGET_PAGE_BITS)" in compact(page_mask),
            "changed fixed target page mask")

    tcg = check.load(root, "include/tcg/tcg.h")
    op_limit = re.fullmatch(r"returntcg_ctx->nb_ops>=([0-9]+);", compact(function(tcg, "tcg_op_buf_full")))
    require(op_limit is not None, "changed TCG operation buffer test")

    return f"""
namespace NativeTbGate

abbrev Word := BitVec 64

def pageBits : Nat := {int(page[1])}
def opLimit : Nat := {int(op_limit[1])}

def cSamePage (first next : Word) : Bool :=
  ((next ^^^ first) &&& ((~~~(0 : Word)) <<< pageBits)) == 0

inductive Footer where
  | next | exit | tooMany
  deriving DecidableEq

def cFooter (first next : Word) (exitAfterBundle : Bool) : Footer :=
  if exitAfterBundle then .exit else if !cSamePage first next then .tooMany else .next

def cBundleLoop (first next : Word) (exitAfterBundle : Bool) (opCount count maxBundles : Nat) : Bool :=
  decide (cFooter first next exitAfterBundle = .next) &&
    !(decide (opLimit ≤ opCount) || decide (maxBundles ≤ count))

def cMaxBundles (request : Nat) (deferred : Bool) : Nat :=
  if deferred then 1 else request

end NativeTbGate
"""
