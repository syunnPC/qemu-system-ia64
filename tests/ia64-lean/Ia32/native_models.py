# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the native IA-32 mode entry gate and inherited model properties."""

import json
import re

import check as bridge


def model_projection(cpu, body, full):
    table = bridge.get_match(
        r"static const TypeInfo ia64_cpu_type_info\[\]\s*=\s*\{(.*?)\n\};",
        cpu, "native IA-32 concrete CPU table"
    )[1]
    roots = dict(re.findall(
        r"static const IA64CPUModelDef ia64_cpu_model_(\w+)\s*=\s*\{.*?"
        r"\.has_native_ia32\s*=\s*(true|false),", cpu, re.S
    ))
    definitions = {}
    abstract = set()
    for row in re.findall(r"\{([^{}]+)\}", table):
        named = re.search(r'\.name\s*=\s*IA64_CPU_TYPE_NAME\("([^"]+)"\)', row)
        if not named:
            continue
        tag = named[1]
        if re.search(r"\.abstract\s*=\s*true", row):
            abstract.add(tag)
        source = re.search(r"\.class_data\s*=\s*&ia64_cpu_model_(\w+),", row)
        if source:
            definitions[tag] = (roots[source[1]] == "true", None)
        else:
            parent = bridge.get_match(r'\.parent\s*=\s*IA64_CPU_TYPE_NAME\("([^"]+)"\)', row,
                                      f"native IA-32 parent of {tag}")[1]
            definitions[tag] = (None, parent)
    for method in ("ia64_cpu_variant_class_init", "ia64_cpu_tukwila_class_init"):
        if "has_native_ia32" in body(full, "target/ia64/cpu.c", method):
            raise ValueError(f"{method} overrides native IA-32 execution")
    bridge.get_match(r"icc->has_native_ia32 = model->has_native_ia32;",
                     body(full, "target/ia64/cpu.c", "ia64_cpu_model_class_init"), "inherit native IA-32 setting")
    entries = bridge.get_match(r"ia64_cpu_aliases\[\] = \{(.*?)\n\};", cpu, "native model aliases")[1]
    aliases = dict(re.findall(r'\{\s*"([^"]+)",\s*"([^"]+)"\s*\}', entries))
    bridge.get_match(r"cpu_model = ia64_cpu_aliases\[i\].model;\s*break;",
                     body(full, "target/ia64/cpu.c", "ia64_cpu_class_by_name"), "alias class lookup")

    def enabled(name, seen):
        if name in seen:
            raise ValueError(f"Cycle resolving native IA-32 model {name}")
        value, parent = definitions.get(name, (None, aliases.get(name)))
        if parent is None:
            if value is None:
                raise ValueError(f"Unknown native IA-32 model {name}")
            return value
        return enabled(parent, {*seen, name})

    visible = sorted((definitions.keys() - abstract) | aliases.keys())
    result = {name: enabled(name, set()) for name in visible}
    return "def nativeModelTable : List (String × Bool) := [" + ", ".join(
        f"({json.dumps(name)}, {str(value).lower()})" for name, value in result.items()
    ) + "]"


def projections(sources, body, require_same):
    rse = "target/ia64/arch/rse.c"
    for name in ("IA64_PSR_DI", "IA64_PSR_IS"):
        yield bridge.macro(sources["target/ia64/cpu.h"], name)
    patterns = (
        ("ia64_rse_br_ia", "env->psr", "jump"),
        ("ia64_rfi", "ipsr", "rfi"),
    )
    for function, psr, kind in patterns:
        source = body(sources, rse, function)
        gate = bridge.get_match(
            r"if \(([^{};]+!ia64_env_cpu_class\(env\)->has_native_ia32)\) \{\s*"
            r"ia64_raise_disabled_isa_transition\(env, fault_ip, fault_slot\);\s*}", source, f"native IA-32 {kind} gate"
        )[1]
        gate = gate.replace("!ia64_env_cpu_class(env)->has_native_ia32", "!supported").replace(psr, "psr")
        yield f"bool cNative_{kind}(uint64_t psr, bool supported) {{ return {gate}; }}"
    raise_disabled = body(sources, "target/ia64/arch/exception.c", "ia64_raise_disabled_isa_transition")
    require_same(raise_disabled, """
        env->cr_isr = 4ULL << 4;
        ia64_raise_exception(env, IA64_EXCP_DISABLED_ISA_TRANSITION, fault_ip, 0, fault_slot);
    """, "disabled native IA-32 transition fault")
