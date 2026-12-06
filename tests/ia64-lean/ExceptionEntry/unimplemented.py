# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the native unimplemented instruction address delivery arm."""

import re
from pathlib import Path
import tempfile

from ExceptionEntry import check, completion


def address_models(cpu, header):
    arm = r"(?:icc->|\.)(phys_addr_bits|impl_va_msb)\s*=\s*(\w+)"
    classes = {
        "base": check.body(cpu, "ia64_cpu_class_init"),
        "tukwila": check.body(cpu, "ia64_cpu_tukwila_class_init"),
    }
    for profile in ("merced", "madison", "montecito"):
        classes[profile] = check.get_match(
            rf"static const IA64CPUModelDef ia64_cpu_model_{profile} = \{{(.*?)^\}};",
            cpu, f"{profile} address limits")[1]
    check.expect(check.body(cpu, "ia64_cpu_model_class_init"),
                 "icc->phys_addr_bits=model->phys_addr_bits;icc->impl_va_msb=model->impl_va_msb;",
                 "model address limits passed to CPU class", full=False)
    if len(re.findall(arm, cpu)) != 2 * len(classes) + 2:
        raise ValueError("new CPU model address limits need specification")
    actual = []
    for model, body in classes.items():
        limits = dict(re.findall(arm, body))
        actual.append((model, *(int(token if token.isdecimal() else check.macro(header, token),
                                    0) for token in (limits["phys_addr_bits"], limits["impl_va_msb"]))))
    return actual


def address_projections(cpu, header):
    models = address_models(cpu, header)
    w = check.Terms(header).word
    pa_mask, pa_test = check.get_match(
        r"uint64_timplemented_mask=([^;]+);return\(addr&([^;]+)\)==0;",
        check.body(header, "ia64_pa_is_implemented"), "physical address check", full=True).groups()
    va_gate, shift_count, va_mask, unimplemented, sign, upper, lower = check.get_match(
        r"uint8_timpl_va_msb=ia64_env_cpu_class_const\(env\)->impl_va_msb;"
        r"if\(impl_va_msb>=(\d+)\)\{returntrue;\}"
        r"\{uint64_tcount=([^;]+);uint64_tmask=([^;]+);"
        r"uint64_tunimplemented=([^;]+);uint64_texpected=([^?]+)\?([^:]+):([^;]+);"
        r"returnunimplemented==expected;\}",
        check.body(header, "ia64_va_is_implemented"), "virtual address check", full=True).groups()
    pa_mask = w(pa_mask, {"ia64_env_cpu_class_const(env)->phys_addr_bits": "paBits"})
    pa_test = w(pa_test, {"implemented_mask": "mask"})
    count = w(shift_count, {"impl_va_msb": "msb"})
    va_mask = w(va_mask, {"count": "count"})
    unimplemented = w(unimplemented, {"impl_va_msb": "msb", "va": "address", "mask": "mask"})
    sign = w(sign, {"impl_va_msb": "msb", "va": "address"})
    upper, lower = w(upper, {"mask": "mask"}), w(lower)
    constructors = " | ".join(name for name, _, _ in models)
    limits = "\n".join(f"  | .{name} => ({pa}, {va})" for name, pa, va in models)
    return f"""
namespace IA64ExceptionEntry

inductive AddressModel where
  | {constructors}

def cAddressLimits : AddressModel → Word × Word
{limits}

def cPaUnimplementedMask (paBits : Word) : Word :=
  let mask := {pa_mask}
  {pa_test}

def cPaImplemented (model : AddressModel) (address : Word) : Bool :=
  address &&& cPaUnimplementedMask (cAddressLimits model).1 == 0

def cVaImplemented (model : AddressModel) (address : Word) : Bool :=
  let msb := (cAddressLimits model).2
  if msb ≥ {va_gate} then true else
    let count := {count}
    let mask := {va_mask}
    let missing := {unimplemented}
    missing == (if {sign} ≠ 0 then {upper} else {lower})

end IA64ExceptionEntry
"""


def generate(root, *, arch_source=None, cpu_source=None):
    arch = check.uncomment(arch_source if arch_source is not None else
                           (root / "target/ia64/arch/exception.c").read_text(encoding="utf-8"))
    cpu = check.uncomment(cpu_source if cpu_source is not None else
                          (root / "target/ia64/cpu.c").read_text(encoding="utf-8"))
    header = check.uncomment((root / "target/ia64/cpu.h").read_text(encoding="utf-8"))
    translator = check.uncomment(
        (root / "target/ia64/translate/translate.c").read_text(encoding="utf-8"))
    check.expect(
        check.body(translator, "ia64_tr_translate_insn"),
        "ia64_gen_check_sequential_native_traps(&insn,skip_x_slot);"
        "ctx->restart.native_trap_saved_psr=false;"
        "if(!known_nullified&&insn.opcode==IA64_OP_MOV_GRPSR){"
        "ctx->restart.native_trap_psr_dynamic=true;"
        "ctx->restart.instruction_debug_psr_dynamic=true;}"
        "if(!known_nullified&&ia64_insn_may_modify_psr_ri(&insn)){"
        "ctx->restart.current_ri_known=false;}"
        "ia64_gen_advance_restart_point(ctx,bundle_ip,slot,skip_x_slot);",
        "advance after a returning native completion helper", full=False,
    )
    dispatch = check.body(arch, "ia64_cpu_do_interrupt")
    delivery = check.body(arch, "ia64_deliver_exception")
    check.expect(
        dispatch,
        "caseIA64_EXCP_UNIMPL_INST_ADDR:"
        "if(ia32_entry_trap||cpu->env.exception_state.native_completion_trap){"
        "fault_addr=cpu->env.exception_state.fault_ip;}"
        "else{cpu->env.ip=cpu->env.psr&IA64_PSR_IT?"
        "ia64_va_canonicalize(&cpu->env,cpu->env.ip):"
        "ia64_pa_canonicalize(&cpu->env,cpu->env.ip);"
        "fault_addr=cpu->env.ip;}break;",
        "native completion target stays uncanonicalized", full=False,
    )
    check.expect(
        dispatch,
        "slot=cpu->env.exception_state.fault_slot;"
        "if(ia32_entry_trap){}elseif(cpu->env.psr&IA64_PSR_IS){slot=0;}"
        "elseif(!cpu->env.exception_state.native_completion_trap&&"
        "ia64_exception_uses_psr_ri_slot(excp,cpu->env.cr_isr)){"
        "slot=(cpu->env.psr&IA64_PSR_RI_MASK)>>IA64_PSR_RI_SHIFT;}",
        "native completion reports the issuing slot", full=False,
    )
    bare = check.get_match(r"if\(!\(cpu->env\.psr&IA64_PSR_IC\)&&"
                           r"!ia64_exception_is_translation_fault\(excp\)&&cpu->env\.cr_iva==0&&"
                           r"\((excp==IA64_EXCP_\w+(?:\|\|excp==IA64_EXCP_\w+)*)\)\)",
                           dispatch, "bare-loader exceptions")[1]
    if "IA64_EXCP_UNIMPL_INST_ADDR" in bare:
        raise ValueError("bare-loader path intercepts native unimplemented completion")
    check.get_match(r"caseIA64_EXCP_UNIMPL_INST_ADDR:(?:caseIA64_EXCP_\w+:)*"
                    r"isr_status=cpu->env\.cr_isr;break;", delivery,
                    "unimplemented completion ISR base")
    if "caseIA64_EXCP_UNIMPL_INST_ADDR:" in check.body(arch, "ia64_exception_writes_ifa"):
        raise ValueError("native unimplemented completion unexpectedly writes IFA")
    check.expect(delivery,
                 "elseif(cpu->env.exception_state.native_completion_trap){"
                 "cpu->env.cr_ipsr|=cpu->env.psr&IA64_PSR_RI_MASK;"
                 "cpu->env.cr_iip=ia64_ip_bundle_addr(cpu->env.ip);"
                 "cpu->env.cr_iipa=cpu->env.exception_state.fault_imm;}",
                 "unimplemented completion saved state", full=False)
    code = int(check.get_match(r"\bIA64_EXCP_UNIMPL_INST_ADDR\s*=\s*(\d+)\s*,", header,
                               "unimplemented instruction address ABI")[1])
    vector = int(check.get_match(r"\[IA64_EXCP_UNIMPL_INST_ADDR\]\s*=\s*(0x[\da-fA-F]+)\s*,",
                                 arch, "native unimplemented instruction address vector")[1], 0)
    return address_projections(cpu, header) + f"""
namespace IA64ExceptionEntry

def cUiNumber : BitVec 32 := {code}

def cUiVector (before : Before) (pending : Pending) : Observation :=
  {{ cStepVector before pending with ip := (before.iva &&& ~~~0x7fff) ||| {vector} }}

end IA64ExceptionEntry
"""


def mutation_checks(root):
    arch = (root / "target/ia64/arch/exception.c").read_text(encoding="utf-8")
    cpu = (root / "target/ia64/cpu.c").read_text(encoding="utf-8")
    corrections = {
        "wrong trap vector": ("[IA64_EXCP_UNIMPL_INST_ADDR] = 0x5e00",
                              "[IA64_EXCP_UNIMPL_INST_ADDR] = 0x6000"),
        "extra Merced physical address bit": (".phys_addr_bits = 44", ".phys_addr_bits = 45"),
    }
    options = ("arch_source", "cpu_source")
    witnesses = (
        """
private def trapFixture : Before := ⟨0, 0, 0x8000, 0, ⟨0, 0, 0, false⟩, 0,
  false, false, false, true⟩
theorem badVector :
    (cUiVector trapFixture ⟨0, 0, 0, 2, 24, 24, 24⟩).ip ≠ 0x8000 + 0x5e00 := by decide
""",
        """
theorem extraPhysicalBit :
    cPaImplemented .merced (1#64 <<< 44#64) = true ∧
      ((1#64 <<< 44#64).extractLsb' 44 19 != 0) = true := by decide
""",
    )
    base = check.generate(root) + completion.generate(root)
    for (label, (old, new)), source, option, witness in zip(
        corrections.items(), (arch, cpu), options, witnesses, strict=True,
    ):
        if source.count(old) != 1:
            raise ValueError(f"missing mutation target for {label}")
        generated = generate(root, **{option: source.replace(old, new)})
        src = base + generated + "\nnamespace IA64ExceptionEntry\n" + witness + "\nend IA64ExceptionEntry\n"
        with tempfile.TemporaryDirectory(prefix="ia64-unimplemented-address-mutation-") as work:
            path = Path(work) / "Check.lean"
            path.write_text(src, encoding="utf-8")
            check.run_lean(Path(work), path, "-DwarningAsError=true")
        print(f"A1–A5: Lean refuted {label}")
