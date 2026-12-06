# SPDX-License-Identifier: GPL-2.0-or-later
"""Recognize the FCVT.FX/FXU numeric helper path and lift FPSR controls."""

from hashlib import sha256
import re


# Fixed projections of the normalized raw integer arithmetic, the common
# rounding helper with no tail, and the FX transaction's operand selection.
FP_BODIES = {
    "ia64_fpswa_round_right": "93b55e8489e904c9eb3ba1aeb4d6ba2c0447e47c22dc1a65d54db4ad892ef3c9",
    "ia64_fcvt_raw_to_integer": "2100bf8fc462a856f7817d5e9a525a46b0f2cfd176f00ce6e177eeb0462a2cfb",
    "ia64_do_fcvt_fx": "35f9a2f896957df5508f1388227ae5ef96012770ae45d2cd59d96bbc606b1e8a",
    "ia64_fp_fcvt_fx": "6bd27c06335f3ae6b0027e692a643aaf0fad94373ede4d7d4559a92cc9f34901",
    "ia64_fr_raw_register_format": "d424b4e9a89f4d34a4a82aa72184776ad5ccd1dc1a174e2651b9dab4d0379b6d",
    "ia64_fpsr_sf_shift": "8ea53bba0c5848fef0cedf4024d963fb975f726d7ade58e0e9368736a5fa8215",
    "ia64_fpsr_sf_controls": "307d5e83964c1b02fdf225ee7d0c73b8debed845d813ac35aee140150dea9830",
    "ia64_fp_context_sf": "652deec1fe7a4b2e27e93f8877747764992215094824a0d9da705f936c3d547a",
    "ia64_fp_end": "b02cab88903c9127c69713615464492065e9536d649c27d094bda4b143866473",
    "ia64_fp_begin": "b68a0bd84df6a9a66f5892d0d2d43995616b2f5acc39b420ffc306dce27b5daf",
    "ia64_fp_end_context": "6f414e334e067d52a00a5ebe3be84ee64e942970cd5186b45654aa3fba2a6923",
    "ia64_fp_begin_context": "a7181217e666be6ad0d4705d09723d1091de1f292e71ccee0891b3749442df2b",
    "ia64_fp_active_traps": "a3f3531ae0bc8c03ba1d522e2722e662b502b444eb4234c509e7e2f361b1c484",
    "ia64_fp_completion_traps": "9c933a6411b92045472b6c5c8d9d3188304942acf49de2bd296391f612020e82",
    "ia64_fp_restore_state": "c9814eb15b84b2affde5c876695cd114719396e1a7a0aea38e8cc7b35a0b0788",
    "ia64_raise_fp_fault": "073d07e7a7732023e10efa99c5730c515d0c411a19dd2410e38130cbc715f70f",
    "ia64_fp_soft_flags_to_ia64": "0f517ef514850b8b10e6d63c1560e5e0d1b090a6709dcc5a3e1c3f9e4a07a4d1",
    "ia64_fp_register_format_is_unnormal": "5190ee9a1199fcb54b34f08bc97570c45aae1ffe5052adcc9897e69d925a5bef",
    "ia64_fp_note_unnormal_operand": "b48d70d029daf3dda378d014fadb1e67e5fe58c891cdc74bc00416b5a4ff869d",
}

TRANSACTION_WRITES = {
    "ia64_fp_backup_fr": "d77ee4bee9c1cdf812babb574c0a67299e6dec5a5550bd9d9f744715a067151d",
    "ia64_fr_write_sig": "1902a1fa6357708aadea6ca15a0a8f7d80d6bd3fa254beafef52d38c66ce90fa",
    "ia64_fr_write_nat": "17eac28a03c0f2a15caaebd18dcbc56cd1d586760a44f437a3d91225465877f9",
}


def generate_fixed_round(fp, fpgen, helper, header, cpu_header, helpers, opcodes, translate,
                         definition, macro, get_match):
    bodies = {}
    for text, pins in (
        (fp, FP_BODIES),
        (fp.replace("static inline void ", "static void "), TRANSACTION_WRITES),
        (translate, {
            "ia64_insn_fp_read_sets": "32fdfb44f4ba8b3e9ddac789eab820ea2c294399bf33aedb94381f3e82e4ef75",
            "ia64_insn_fp_write_sets": "8d22cfe1fd2a2b2d2d0221de8d36a7c408d8fb0c92b1b1692e7b19333fa17506",
        }),
        (helper, {"helper_fcvt_fx": "997988ad672bba0b913d21bb5d2bca6f0b69c2326a2df853c3d7b34c8d2bb58d"}),
        (fpgen, {"ia64_fp_context": "f736c4ec8bcb9567bc5f936bc9a00882baf4d282689bf4c3d46eb833e539bf17"}),
    ):
        for name, digest in pins.items():
            lifted = definition(text, name)
            if sha256(lifted.encode()).hexdigest() != digest:
                raise ValueError(f"Changed fixed conversion data path: {name}")
            bodies[name] = lifted
    init = definition(translate, "ia64_tr_init_disas_context")
    get_match(re.escape("ctx->fp=(IA64TranslationFPState){0};"), init,
              "fresh native TB starts with no FP access assumptions")
    get_match(re.escape("ctx->reg.pr_known_zero=0;ctx->reg.pr_known_one=1;"), init,
              "fresh native TB starts with only P0 known true")
    get_match(re.escape("ctx->restart.track_psr_suppression="
                         "ctx->base.tb->flags&IA64_TB_FLAG_PSR_SUPPRESS;"),
              init, "fresh native TB takes suppression tracking from its key")
    model_decode = definition(translate, "ia64_decode_insn_for_model")
    get_match(re.escape("Ia64Instructioninsn=ia64_decode_insn(unit,raw,address,slot);returninsn;"),
              model_decode, "the model decoder forwards the native conversion", full=True)
    for bit, offset in (("IS", 34), ("ID", 37), ("DA", 38), ("DD", 39), ("ED", 43), ("IA", 45)):
        get_match(rf"\(1ULL\s*<<\s*{offset}\)", macro(cpu_header, f"IA64_PSR_{bit}").strip(),
                  f"ordinary conversion PSR.{bit} position", full=True)
    get_match(
        r"(?m)^#define IA64_PSR_FAULT_SUPPRESS_MASK\s*\\\n\s*"
        r"\(IA64_PSR_ID \| IA64_PSR_DA \| IA64_PSR_DD \| IA64_PSR_ED \| IA64_PSR_IA\)",
        cpu_header, "ordinary conversion PSR suppression mask")
    table = re.findall(r"IA64_OPCODE\((\w+),", opcodes)
    target = definition(translate, "ia64_insn_has_invalid_fp_target")
    get_match(re.escape("(opcode>=IA64_OP_FMOV&&opcode<=IA64_OP_FCVT_FXU)"),
              target, "FCVT fixed floating destination range")
    for op in ("FCVT_FX", "FCVT_FXU", "FCVT_XF"):
        if not table.index("FMOV") <= table.index(op) <= table.index("FCVT_FXU"):
            raise ValueError(f"{op} not covered by floating target validation")
    for op in ("FCVT_FX", "FCVT_FXU"):
        get_match(rf"^IA64_OPCODE\({op},\s*FP,\s*false,\s*UNKNOWN\)",
                  opcodes, f"F10 {op} uses the floating generator")
    get_match(re.escape("DEF_HELPER_6(fcvt_fx,void,env,i32,i32,i32,i32,i32)"),
              re.sub(r"\s+", "", helpers), "F10 TCG helper signature")
    call = get_match(
        r"caseIA64_OP_FCVT_FX:caseIA64_OP_FCVT_FXU:gen_helper_fcvt_fx\(tcg_env,"
        r"tcg_constant_i32\(op->destination\),tcg_constant_i32\(op->source1\),"
        r"tcg_constant_i32\(insn->opcode==IA64_OP_FCVT_FXU\),"
        r"tcg_constant_i32\(\(op->immediate>>(\d+)\)&1\),ia64_fp_context\(insn\)\);break;",
        definition(fpgen, "ia64_gen_fp"), "F10 TCG helper operands",
    )
    get_match(re.escape("returncontext&IA64_FP_CONTEXT_SF_MASK;"),
              bodies["ia64_fp_context_sf"], "F10 decoded status field", full=True)
    get_match(
        r"(?m)^#define IA64_FP_CONTEXT\(sf, precision\)\s*\\\n"
        r"\s*\(\(\(sf\) & IA64_FP_CONTEXT_SF_MASK\) \|\s*\\\n"
        r"\s*\(\(precision\) << IA64_FP_CONTEXT_PREC_SHIFT\)\)",
        cpu_header, "TCG encodes the selected status field")
    minimum = int(get_match(r"exp=input->exp==0\?(0x[\da-fA-F]+):",
                            bodies["ia64_fcvt_raw_to_integer"], "F10 minimum exponent")[1], 0)
    trunc, rc = get_match(r"rounding=is_trunc\?(\d+):\(\(ia64_fpsr_sf_controls\(env,sf\)>>(\d+)\)&3\);",
                          bodies["ia64_do_fcvt_fx"], "F10 truncation overrides rounding").groups()

    def constant(source, name):
        return int(macro(source, name).strip().rstrip("uUlL"), 0)

    special = constant(header, "IA64_FP_REG_SPECIAL_EXP")
    integer = constant(header, "IA64_FP_REG_INTEGER_EXP")
    sf0 = constant(fp, "IA64_FPSR_SF0_SHIFT")
    size = constant(fp, "IA64_FPSR_SF_BITS")
    controls = constant(fp, "IA64_FPSR_SF_CONTROLS_MASK")
    sf_mask = constant(cpu_header, "IA64_FP_CONTEXT_SF_MASK")
    flags_shift = constant(fp, "IA64_FPSR_SF_FLAGS_SHIFT")
    traps_mask = constant(fp, "IA64_FPSR_TRAPS_MASK")
    end = bodies["ia64_fp_end"]
    fault_mask = int(get_match(r"if\(enabled&(0x[\da-f]+)\)\{ia64_raise_fp_fault\(env,enabled&\1\);\}",
                               end, "F10 immediate exception mask")[1], 0)
    completion_mask = int(get_match(r"if\(enabled&(0x[\da-f]+)\)\{uint32_tslot=",
                                    end, "F10 completion exception mask")[1], 0)
    report_shift = int(get_match(r"fp_isr=\(reported<<(\d+)\)\|IA64_ISR_CODE_FP;",
                                 end, "F10 completion ISR field")[1])
    code_fp = int(get_match(r"^\(1ULL\s*<<\s*(\d+)\)$", macro(cpu_header, "IA64_ISR_CODE_FP"),
                            "F10 FP trap ISR bit")[1])
    code_fpa = int(get_match(r"^\(1ULL\s*<<\s*(\d+)\)$", macro(fp, "IA64_FP_ISR_FPA_HI"),
                             "F10 FPA trap ISR bit")[1])
    td = int(get_match(r"^\(1U\s*<<\s*(\d+)\)$", macro(fp, "IA64_FPSR_SF_TD"),
                       "F10 status field trap disable bit")[1])
    indef = int(get_match(r"result=UINT64_C\((0x[\da-fA-F]+)\);",
                          bodies["ia64_do_fcvt_fx"], "F10 integer indefinite payload")[1], 0)
    return f"""
namespace IA64.Floating.FixedRound

def cFxMinExponent : Nat := {minimum}
def cFxSpecialExp : Nat := {special}
def cFxIntegerExp : Nat := {integer}

def cFxTruncate (immediate : BitVec 2) : Bool := immediate.getLsbD {call[1]}

def cFxMode (fpsr : Word) (sf : BitVec 2) (truncate : Bool) : BitVec 2 :=
  if truncate then {trunc} else
  ((((fpsr >>> ({sf0} + {size} * (sf &&& {sf_mask}).toNat)) &&& {controls}) >>> {rc}).setWidth 2)

def cFxIndefinite : Word := {indef}

def cFxExceptionMask (fpsr : Word) (sf : BitVec 2) : BitVec 6 :=
  let controls := (fpsr >>> ({sf0} + {size} * sf.toNat)) &&& {controls}
  if controls.getLsbD {td} then {traps_mask} else (fpsr &&& {traps_mask}).setWidth 6

def cFxStatusCommit (fpsr : Word) (sf : BitVec 2) (flags : BitVec 6) : Option Word :=
  if flags &&& ~~~(cFxExceptionMask fpsr sf) = 0 then
    some (fpsr ||| (flags.zeroExtend 64 <<< ({sf0} + {size} * sf.toNat + {flags_shift})))
  else none

inductive FxFinalize where
  | returned (fpsr : Word)
  | beforeWrite (isr : BitVec 16)
  | afterWrite (fpsr : Word) (isr : BitVec 16)
  deriving DecidableEq

def cFxFinalize (fpsr : Word) (sf : BitVec 2) (flags : BitVec 6) (away : Bool) : FxFinalize :=
  let pending := flags &&& ~~~(cFxExceptionMask fpsr sf)
  if pending &&& {fault_mask}#6 ≠ 0 then .beforeWrite ((pending &&& {fault_mask}#6).zeroExtend 16)
  else
    let status := fpsr ||| (flags.zeroExtend 64 <<< ({sf0} + {size} * sf.toNat + {flags_shift}))
    if pending &&& {completion_mask}#6 ≠ 0 then
      .afterWrite status (((pending &&& {completion_mask}#6).zeroExtend 16 <<< ({report_shift} : Nat)) |||
        {1 << code_fp} ||| (if away then {1 << code_fpa} else 0))
    else .returned status

end IA64.Floating.FixedRound
"""
