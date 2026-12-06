#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check native register transfers and mixed ordinary ALU/register TCG traces."""

import argparse
import re
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from ExceptionEntry import native_context
from Functions import native_register_emission, native_tb_gate
from Functions.native_registers import native_registers
from Integer.check import compact, require
from FullDecode.forms import ALU
from Functions import allocate_emission, application_register_read, control_register_read
from Functions import break_selected, status_register_write
from Functions import system_register_guards, system_register_read
from SlotControl import add, alu, bundle, check, generic_tail, movl
from SlotControl.reify import fixed, function
from Tcg.flow import FLOW_BODIES


def check_move_routes(root):
    translator = check.load(root, "target/ia64/translate/translate.c")
    for name, digest in movl.CONTROL.items():
        fixed(translator, name, digest)
    for name in (
        "ia64_update_nat_known", "ia64_nat_after_predication", "ia64_nat_merge",
        "ia64_nat_set_known", "ia64_nat_result_known", "ia64_nat_result_policy",
        "ia64_invalidate_nat_known_for_insn", "ia64_insn_may_rewrite_stacked_gr_view",
        "ia64_insn_may_swap_banked_gr", "ia64_update_predicate_known",
        "ia64_insn_writes_predicate_pair", "ia64_insn_predicate_write_mask",
        "ia64_invalidate_predicate_mask", "ia64_update_rse_dirty_known",
        "ia64_insn_resets_rse_dirty", "ia64_insn_may_preserve_gr_destination",
        "ia64_rse_dirty_set_known", "ia64_current_insn_definitely_executes",
        "ia64_update_cached_register_state", "ia64_insn_may_modify_cfm_sof",
    ):
        fixed(translator, name, FLOW_BODIES[name])
    opcodes = {"MOV_BRGR", "MOV_PRGR", "MOV_PR_ROT_IMM", "MOV_GRPR", "MOV_GRBR", "MOV_CURRENT_IP", "MOV_UMGR", "MOV_PSRGR", "MOV_RRGR"}
    opcodes.update(ALU)
    for name in (
        "ia64_insn_may_modify_native_trap_psr", "ia64_insn_may_set_psr_ic",
        "ia64_insn_may_modify_psr_ic", "ia64_insn_may_set_fault_suppression",
    ):
        body = compact(function(translator, name))
        categories = set(re.findall(r"caseIA64_OP_(\w+):", body))
        require("default:returnfalse;" in body and not opcodes.intersection(categories),
                f"changed native register transfer PSR tracking in {name}")
    require(compact(function(translator, "ia64_insn_may_modify_psr_ri")) ==
            "returninsn->opcode==IA64_OP_MOV_GRPSR;", "changed native move RI tracking")
    table = compact(check.load(root, "target/ia64/decode/opcode.inc"))
    for mnemonic, effects in (
        ("MOV_BRGR", "true,CLEAR"), ("MOV_PRGR", "true,CLEAR"), ("MOV_CURRENT_IP", "true,CLEAR"), ("MOV_UMGR", "true,CLEAR"), ("MOV_PSRGR", "true,CLEAR"), ("MOV_RRGR", "true,CLEAR"),
        ("MOV_PR_ROT_IMM", "false,UNKNOWN"), ("MOV_GRPR", "false,UNKNOWN"), ("MOV_GRBR", "false,UNKNOWN"),
    ):
        require(table.count(f"IA64_OPCODE({mnemonic},SYSTEM,{effects})") == 1,
                f"changed register write classification or dispatch for {mnemonic}")
    operands = compact(check.load(root, "target/ia64/decode/operand.h"))
    for name, fields, immediate in (
        ("IA64DecodedOperands", "r1 r2 r3 p1 p2 b1 b2 sf fp_precision", "imm"),
        ("IA64CommonOperands", "destination source1 source2 auxiliary1 auxiliary2 branch1 "
                               "branch2 status_field precision", "immediate"),
        ("IA64SystemOperands", "destination source register_index auxiliary1 auxiliary2 "
                               "branch_destination branch_source status_field precision", "immediate"),
    ):
        members = "".join(f"uint8_t{field};" for field in fields.split())
        require(f"typedefstruct{name}{{{members}int64_t{immediate};}}{name};" in operands,
                f"changed register transfer operand layout {name}")
    union = operands.split("typedefunionIA64Operands{", 1)[1].split("}IA64Operands;", 1)[0]
    require(all(view in union for view in ("IA64DecodedOperandsdecoder;",
                                          "IA64CommonOperandscommon;", "IA64SystemOperandssystem;")),
            "missing shared native register move operand views")


def generate(root):
    check_move_routes(root)
    return "\n\n".join([
        add.generate(root, check.generate(root), opcodes=ALU),
        bundle.lift_decoder(root, (
            *ALU, "MOV_BRGR", "MOV_PRGR", "MOV_PR_ROT_IMM", "MOV_GRPR", "MOV_GRBR",
            "MOV_CURRENT_IP", "MOV_UMGR", "MOV_PSRGR", "MOV_RRGR", *system_register_read.OPCODES, "ALLOC", "MOV_CRGR", "MOV_ARGR", "MOV_GRCR", "MOV_GRAR", "MOV_IMMAR",
            *status_register_write.OPCODES, "BREAK",
        )),
        (HERE.parent / "SlotControl" / "Bundle.lean.inc").read_text(encoding="utf-8"),
        alu.dispatch(root),
        (HERE.parent / "SlotControl" / "Alu.lean.inc").read_text(encoding="utf-8"),
        (HERE.parent / "Tcg" / "Facts.lean.inc").read_text(encoding="utf-8"),
        native_registers(root),
        (HERE / "NativeRegisterBundle.lean.inc").read_text(encoding="utf-8"),
        "namespace NativeRegisterEmission\n" + native_register_emission.lift(root) +
        "end NativeRegisterEmission",
        generic_tail.generate(root, extra_helpers=(
            *system_register_read.HELPERS, *system_register_guards.VALIDATORS,
            *application_register_read.HELPERS, *status_register_write.HELPERS, *break_selected.HELPERS,
            "alloc_rse", "read_cr", "write_cr",
        )),
        (HERE.parent / "SlotControl" / "GenericBookkeeping.lean.inc").read_text(encoding="utf-8"),
        (HERE / "NativeRegisterEmission.lean.inc").read_text(encoding="utf-8"),
        (HERE / "PredicateMaskEmission.lean.inc").read_text(encoding="utf-8"),
        (HERE / "NativeTransferEmission.lean.inc").read_text(encoding="utf-8"),
        system_register_guards.generate(root),
        system_register_read.generate(root),
        allocate_emission.generate(root),
        control_register_read.generate(root),
        application_register_read.generate(root),
        status_register_write.generate(root),
        native_tb_gate.generate(root),
        native_context.generate(root).replace("open IA64Add\n", "open IA64Add IA64Slot\n"),
        (HERE / "NativeRegisterLifecycle.lean.inc").read_text(encoding="utf-8"),
        (HERE / "NativeIpFamily.lean.inc").read_text(encoding="utf-8"),
        (HERE / "NativeBrFamily.lean.inc").read_text(encoding="utf-8"),
        break_selected.generate(root),
        (HERE / "UserMaskFamily.lean.inc").read_text(encoding="utf-8"),
        (HERE / "MoveUserMaskFamily.lean.inc").read_text(encoding="utf-8"),
        (HERE / "MovePredicatesFamily.lean.inc").read_text(encoding="utf-8"),
    ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    program = generate(args.source_root)
    if args.emit_lean:
        args.emit_lean.write_text(program, encoding="utf-8")
        return
    checked = check.lean(program)
    if checked.returncode != 0:
        raise SystemExit(checked.stdout + checked.stderr)
    print("PASS Native register transfers and mixed A1–A5/I21–I25 TCG continuation traces")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
