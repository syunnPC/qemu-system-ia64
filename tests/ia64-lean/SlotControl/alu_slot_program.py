# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the admitted native A1–A5 program to the actual slot caller order."""

import re

from FullDecode.forms import ALU
from Integer import check as c
from SlotControl import check
from SlotControl.reify import fixed


SLICES = {
    "ia64_gen_insn": "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d",
    "ia64_gen_prepare_insn": "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703",
    "ia64_gen_dispatch": "3bc4394b720eecbf04ab698867bd569d144c6b7f4d41adce9a1d07e495e2755b",
    "ia64_tr_translate_insn": "20bcdf87f0506b2138d5b738068091c1edb0625ebab566ba3c0c32dd5380cc38",
    "ia64_gen_save_fault_slot_for_exit": "3c848fdca3220a266132726b31f86115516d60486b024f7cdaea175c9a341a73",
    "ia64_gen_set_fault_slot": "0e7e53185772c27a8081b79722eb19a589a275fc076b9c9b7087c7018dca0cc0",
    "ia64_gen_lookup_or_exit": "5fd471065742e54f8141895323e6b68c5f44b91f5db501f90af7d00450b973a4",
    "ia64_insn_writes_gr_r1": "bd78788433b765d5d182dd911fff0cc99054f8a553dff2f8ee7eb8ef0622003a",
    "ia64_insn_may_modify_psr_ri": "82d0fd9eeb8916728540acda46aae41af5e22dab656d9d973af56d66afd4cc1a",
    "ia64_insn_may_modify_native_trap_psr": "1eb9b45aa73f69e9bcb8c68603b5267efcd9956edcce6f86b96661608e4d6f84",
    "ia64_insn_may_set_fault_suppression": "4c427f0aa5b536ea7022ae0d8c6e77174ca86c46e3a4a954078462ae8ecf05d7",
}


def validate_frame_ir(root):
    source = check.load(root, "tcg/tcg-op.c")
    branches = {
        "tcg_gen_ld8u_i32": "tcg_gen_ldst_op_i32(INDEX_op_ld8u,ret,arg2,offset);",
        "tcg_gen_op4ii_i32": "returntcg_gen_op4(opc,TCG_TYPE_I32,tcgv_i32_arg(a1),tcgv_i32_arg(a2),a3,a4);",
        "tcg_gen_brcond_i32":
            "if(cond==TCG_COND_ALWAYS){tcg_gen_br(l);}elseif(cond!=TCG_COND_NEVER){"
            "TCGOp*op=tcg_gen_op4ii_i32(INDEX_op_brcond,arg1,arg2,cond,label_arg(l));"
            "add_as_label_use(l,op);}",
        "tcg_gen_brcondi_i32":
            "if(cond==TCG_COND_ALWAYS){tcg_gen_br(l);}elseif(cond!=TCG_COND_NEVER){"
            "tcg_gen_brcond_i32(cond,arg1,tcg_constant_i32(arg2),l);}",
    }
    for name, body in branches.items():
        c.require(c.compact(c.function(source, name)) == body, f"Unexpected 32-bit frame IR in {name}")


def generate_slot_program(root):
    validate_frame_ir(root)
    source = check.load(root, "target/ia64/translate/translate.c")
    for name, digest in SLICES.items():
        fixed(source, name, digest)
    opcodes = check.load(root, "target/ia64/decode/opcode.inc")
    for name in ALU:
        c.require(re.search(rf"^IA64_OPCODE\({name}, INTEGER, true, ", opcodes, re.M),
                  f"{name} no longer uses the integer writer and frame check")
    header = check.load(root, "target/ia64/cpu.h")
    fields = re.search(r"#define\s+IA64_PSR_FAULT_SUPPRESS_MASK\s*\\\s*\(([^)]+)\)", header)
    c.require(fields is not None, "Missing suppression storage mask")
    mask = 0
    for field in fields[1].split("|"):
        bit = re.search(rf"^#define\s+{field.strip()}\s+\(1ULL << (\d+)\)\s*$",
                        header, re.M)
        c.require(bit is not None, "Unrecognized suppression bit")
        mask |= 1 << int(bit[1])
    return f"""
namespace IA64Alu

open IA64Slot

private def cNormalIssue (o : AluSlotOptions) (d : IA64Tcg.Slot) (body : List IrValueInsn) :
    List AluSlotOp :=
  let qualification := cPredicateGate d.qp o.facts.predicate
  let exec := List.map AluSlotOp.frame
    (cFrameOps d.dst o.facts.checkedSof o.cachedSof d.ip d.raw (BitVec.ofNat 32 d.ri.val)) ++
    body.map AluSlotOp.value
  match qualification with
  | .nullified => []
  | .direct => exec
  | .skipWhen cond qp => .predicateBranch cond qp :: (exec ++ [.afterPredicate])

private def cIssue (o : AluSlotOptions) (d : IA64Tcg.Slot) (body : List IrValueInsn)
    (fast : Option (List IrValueInsn)) : List AluSlotOp :=
  if fastGuard d o.facts then (fast.map (List.map AluSlotOp.value)).getD (cNormalIssue o d body)
  else cNormalIssue o d body

private def cSuccessSlot (slot : IA64Slot.Slot) : BitVec 32 :=
  if slot.number = 2 then 0 else (slot.number + 1).setWidth 32

def cSlotProgram (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (body : List IrValueInsn) (fast : Option (List IrValueInsn)) : List AluSlotOp :=
  let slot := IA64Add.realSlot d.ri
  let ri := BitVec.ofNat 64 d.ri.val
  [.control (emitRI o.knownRI ri)] ++
  (cDebugOps o.dynamicDebug o.enabledDebug d.ip (BitVec.ofNat 32 d.ri.val)).map .debug ++
  (if o.trackSuppression then [.saveSuppression {mask}] else []) ++
  cIssue o d body fast ++
  [.control (emitSuccess o.knownIC o.recordIIPA o.trackSuppression d.ip),
   .control (emitNative s false o.dynamicTrap o.singleStep o.virtual o.vaImplemented o.paImplemented d.ip slot false),
   .control (emitAdvance (some ri) d.ip slot false)] ++
  (if o.trackSuppression then
    [.saveGroup o.nextGroup, .saveFaultSlot (cSuccessSlot slot), .lookupOrExit o.irqDeferred] else [])

end IA64Alu
"""
