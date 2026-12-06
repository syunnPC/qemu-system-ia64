# SPDX-License-Identifier: GPL-2.0-or-later
"""Recover FP selector operands for generic environment loads and stores."""

import re
import subprocess

from HelperEmitters.check import HOSTS

from Integer import check as c
from SlotControl import check


def emit(root, *, significand=False):
    cpu = check.load(root, "target/ia64/cpu.h")
    fp = check.load(root, "target/ia64/internals.h")
    translation = check.load(root, "target/ia64/translate/translate.c")
    tcg = check.load(root, "tcg/tcg-op.c")
    count = re.search(r"^#define IA64_FR_COUNT\s+(\d+)$", cpu, re.M)
    isr = re.search(r"\bIA64_CR_ISR\s*=\s*(\d+),", cpu)
    c.require(count and isr, "Missing FR count or CR.ISR index")
    cpu_fields = c.compact(cpu.split("typedef struct CPUArchState {", 1)[1])
    for field in ("uint8_tcfm_rrb_fr;", "IA64FPStatefp;", "uint64_tcr[IA64_CR_COUNT];"):
        c.require(field in cpu_fields, f"Changed FP environment field {field}")
    c.require(re.search(r"^#define cr_isr\s+cr\[IA64_CR_ISR\]$", cpu, re.M),
              "Changed CR.ISR field")
    fp_prefix = fp.split("typedef struct IA64FPState {", 1)[1].split(
        "IA64FPTransactionState transaction;", 1)[0]
    fp_fields = c.compact(fp_prefix)
    layout = (
        ("fr", "uint64_t", "IA64_FR_COUNT", 8),
        ("fr_nat", "uint64_t", "2", 8),
        ("fr_sig", "uint64_t", "2", 8),
        ("fr_ext_mant", "uint64_t", "IA64_FR_COUNT", 8),
        ("fr_ext_exp", "uint32_t", "IA64_FR_COUNT", 4),
        ("fr_ext_sign", "uint64_t", "2", 8),
        ("fr_ext_valid", "uint64_t", "2", 8),
        ("fr_int_value", "uint64_t", "IA64_FR_COUNT", 8),
        ("fr_int_origin", "uint64_t", "2", 8),
        ("rotating_fr_live", "bool", None, 1),
        ("rotating_fr_materialized_rrb", "uint8_t", None, 1),
    )
    fields = "".join(f"{ctype}{name}" + (f"[{n}]" if n else "") + ";"
                     for name, ctype, n, _ in layout)
    c.require(fp_fields == fields, "Changed FP projected field layout")
    offsets = {}
    offset = 0
    for name, _, length, size in layout:
        offset = ((offset + size - 1) // size) * size
        offsets[name] = offset
        offset += size * (int(count[1]) if length == "IA64_FR_COUNT" else int(length or 1))

    # Verify the real declaration prefix on each supported C ABI. The
    # enclosing CPU state offsets remain symbolic to avoid truncating its
    # configuration-dependent layout into this standalone projection.
    fixture = f"""
typedef __UINT64_TYPE__ uint64_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT8_TYPE__ uint8_t;
typedef _Bool bool;
#define IA64_FR_COUNT {count[1]}
typedef struct {{ {fp_prefix} }} FP;
"""
    for name, _, length, size in layout:
        member = f"((FP *)0)->{name}"
        element = f"{member}[0]" if length else member
        fixture += (f'_Static_assert(__builtin_offsetof(FP, {name}) == {offsets[name]}, "{name}");\n'
                    f'_Static_assert(sizeof({element}) == {size}, "{name} width");\n')
    for target in HOSTS.values():
        subprocess.run(["clang", "-target", target, "-std=c11", "-ffreestanding",
                        "-fsyntax-only", "-x", "c", "-"], input=fixture, text=True, check=True)
    operands = [
        ("ia64_gen_check_disabled_fp", "tcg_gen_st_i64",
         "isr,tcg_env,offsetof(CPUIA64State,cr_isr)", "i64", "st"),
        ("ia64_gen_sync_rotating_fr", "tcg_gen_ld8u_i32",
         "current,tcg_env,offsetof(CPUIA64State,cfm_rrb_fr)", "i32", "ld8u"),
        ("ia64_gen_sync_rotating_fr", "tcg_gen_ld8u_i32",
         "materialized,tcg_env,offsetof(CPUIA64State,fp.rotating_fr_materialized_rrb)",
         "i32", "ld8u"),
    ]
    if significand:
        operands += [
            ("ia64_gen_fr_sig_set", "tcg_gen_st_i64",
             "cpu_fr[reg],tcg_env,offsetof(CPUIA64State,fp.fr_int_value[reg])", "i64", "st"),
            ("ia64_gen_fr_mark_written", "tcg_gen_st8_i32",
             "tcg_constant_i32(1),tcg_env,offsetof(CPUIA64State,fp.rotating_fr_live)",
             "i32", "st8"),
        ]
    for function, emitter, args, width, index in operands:
        c.require(f"{emitter}({args});" in c.compact(c.function(translation, function)),
                  f"Changed FP memory operands in {function}")
        value, base = ("ret", "arg2") if index == "ld8u" else ("arg1", "arg2")
        body = c.compact(c.function(tcg, emitter))
        c.require(body == f"tcg_gen_ldst_op_{width}(INDEX_op_{index},{value},{base},offset);",
                  f"Changed FP generic operation {emitter}")
    for width in (32, 64):
        body = c.compact(c.function(tcg, f"tcg_gen_ldst_op_i{width}"))
        c.require(body == (f"tcg_gen_op3(opc,TCG_TYPE_I{width},tcgv_i{width}_arg(val),"
                           "tcgv_ptr_arg(base),offset);"),
                  f"Changed generic i{width} memory argument order")
    return f"""
namespace IA64FpMemory

/-- Relative to the source-linked CPUIA64State.fp member, with an
otherwise symbolic CPU layout. The control register array uses its own base. -/
inductive Offset where
  | currentRotation
  | fp (byteOffset : Nat)
  | cr (byteOffset : Nat)
  deriving DecidableEq

def currentRotation : Offset := .currentRotation
def materializedRotation : Offset := .fp {offsets['rotating_fr_materialized_rrb']}
def isr : Offset := .cr {8 * int(isr[1])}
def integerOrigin (r : BitVec 7) : Offset := .fp ({offsets['fr_int_value']} + 8 * r.toNat)
def rotatingLive : Offset := .fp {offsets['rotating_fr_live']}

theorem materializedRotation_matches : materializedRotation = .fp 3665 := rfl
theorem isr_matches : isr = .cr (17 * 8) := rfl
theorem integerOrigin_matches (r : BitVec 7) :
    integerOrigin r = .fp (2624 + 8 * r.toNat) := rfl
theorem rotatingLive_matches : rotatingLive = .fp 3664 := rfl

end IA64FpMemory
"""
