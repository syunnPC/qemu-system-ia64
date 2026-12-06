# SPDX-License-Identifier: GPL-2.0-or-later
"""Project the native RSE initialization and indexed CPUID selection."""

import re


def project_rse(cpu, header, *, body, expression, get_match, macro):
    constants = {}
    for name in ("IA64_GR_COUNT", "IA64_STACKED_GR_BASE", "IA64_STACKED_GR_COUNT"):
        constants[name] = expression(macro(header, name), constants)

    fields = (
        "cfm_sof", "cfm_sol", "cfm_sor", "cfm_rrb_gr", "cfm_rrb_fr", "cfm_rrb_pr",
        "rse.rse_bol", "rse.rse_dirty", "rse.rse_dirty_nat", "rse.rse_clean",
        "rse.rse_clean_nat", "rse.rse_invalid",
    )
    definitions = []
    for route, expected in (("architectural_reset", "architectural"),
                            ("boot_handoff", "firmware")):
        helper = "ia64_cpu_set_" + route + "_rse"
        assignment = "".join(r"env->" + field.replace(".", r"\.") + r"=([^;]+);"
                             for field in fields)
        values = get_match(assignment, body(cpu, helper), helper, full=True).groups()
        actual = "c" + expected.capitalize() + "RseEntry"
        joined = ", ".join(expression(value, constants) for value in values)
        definitions.append(f"""
def {actual} : RseEntry := ⟨{joined}⟩
theorem {actual}_correct : {actual} = {expected}RseEntry := by decide
""")

    rsc = get_match(
        r"cpu->env\.ar_rsc=([^;]+);ia64_cpu_set_architectural_reset_rse\(&cpu->env\);",
        body(cpu, "ia64_cpu_reset_hold"), "reset RSC and frame route",
    )[1]
    get_match(
        r"^CPUIA64State\*env=&cpu->env;constIA64BootInfo\*info=&cpu->boot_info;"
        r"if\(!cpu->boot_info_valid\|\|!cpu->boot_info_pending\)\{return;\}"
        r"cpu->boot_info_pending=false;ia64_cpu_set_boot_handoff_rse\(env\);",
        body(cpu, "ia64_cpu_apply_boot_info"), "firmware handoff frame route",
    )
    definitions.append(f"""
def cResetRsc : Word := {expression(rsc, constants)}

theorem cResetBof_correct :
    {constants["IA64_STACKED_GR_BASE"]} + cArchitecturalRseEntry.bol = 32 := by decide

theorem cResetRsc_correct :
    cResetRsc.extractLsb' 0 2 = 0 ∧ cResetRsc.extractLsb' 2 2 = 0 := by decide
""")
    return "\n".join(definitions)


def project_cpuid(cpu, system, translate, generator, helper,
                  *, body, compact, expression, get_match, macro):
    mask, *values, fallback = get_match(
        r"IA64CPUClass\*icc=ia64_env_cpu_class\(env\);index&=([^;]+);"
        r"switch\(index\)\{" + "".join(rf"case{i}:return([^;]+);" for i in range(5)) +
        r"default:return([^;]+);\}",
        body(system, "ia64_system_read_cpuid"), "indexed CPUID value", full=True,
    ).groups()
    names = {"icc->cpuid_version": "version", "icc->cpuid_features": "features"}
    for name in ("IA64_CPUID_VENDOR0", "IA64_CPUID_VENDOR1", "IA64_CPUID_SERIAL"):
        names[name] = expression(macro(system, name), {})
    choices = [names[value] for value in values]
    serial = names["IA64_CPUID_SERIAL"]
    get_match(
        r"returnia64_system_read_cpuid\(env,index\);",
        body(helper, "helper_read_cpuid"), "indexed CPUID helper", full=True,
    )
    count = get_match(
        r"caseIA64_OP_MOV_CPUID_INDEXED:\{TCGv_i64val=tcg_temp_new_i64\(\);"
        r"ia64_gen_check_nat_register\(insn,op->register_index\);"
        r"ia64_gen_check_register_index\(insn,ia64_gr_src\(op->register_index\),([^;]+)\);"
        r"ia64_gen_check_virtualization\(insn\);"
        r"gen_helper_read_cpuid\(val,tcg_env,ia64_gr_src\(op->register_index\)\);"
        r"ia64_gen_gr_write_nat_clear\(insn,op->destination,val\);break;\}",
        compact(generator), "indexed CPUID translation",
    )[1]
    index_mask = get_match(
        r"TCGv_i64low8=tcg_temp_new_i64\(\);TCGLabel\*valid=gen_new_label\(\);"
        r"tcg_gen_andi_i64\(low8,index,([^;]+)\);"
        r"tcg_gen_brcondi_i64\(TCG_COND_LTU,low8,count,valid\);"
        r"tcg_gen_st_i64\(tcg_constant_i64\(0x30\),tcg_env,offsetof\(CPUIA64State,cr_isr\)\);"
        r"ia64_gen_raise_exception\(IA64_EXCP_RESERVED_REG_FIELD,insn->address,insn->raw,insn->slot\);"
        r"gen_set_label\(valid\);",
        body(translate, "ia64_gen_check_register_index"), "reserved index guard", full=True,
    )[1]

    versions = []
    for entry in re.findall(r"\bcpuid_version\s*=\s*([^,;]+)[,;]", cpu):
        if entry.strip() not in ("model->cpuid_version", "variant->cpuid_version"):
            versions.append(expression(entry.strip(), {}))
    if not versions:
        raise ValueError("no native CPUID version initializers")
    return f"""
def cCpuidVersions : List Word := [{", ".join(versions)}]

theorem cCpuidVersions_count :
    cCpuidVersions.all (fun version => cpuidIndex version == 4) = true := by decide

def cCpuidAllowed (reg : Word) : Bool :=
  (reg &&& {expression(index_mask, {})}) < {expression(count, {})}

def cCpuidRead (reg version features : Word) : Word :=
  let index := reg &&& {expression(mask, {})}
  {" ".join(f"if index = {i} then {choice} else" for i, choice in enumerate(choices))}
  {expression(fallback, {})}

theorem cCpuidAllowed_correct (reg version : Word) (count : cpuidIndex version = 4) :
    cCpuidAllowed reg = cpuidInRange reg version := by
  simp only [cCpuidAllowed, cpuidInRange, count]
  clear count
  simp only [cpuidIndex]
  bv_decide

theorem cCpuidRead_correct (reg version features : Word) (allowed : cCpuidAllowed reg = true) :
    cCpuidRead reg version features = intelCpuid reg {serial} version features := by
  simp only [cCpuidRead, intelCpuid, cpuidIndex]
  simp only [cCpuidAllowed] at allowed
  bv_decide
"""
