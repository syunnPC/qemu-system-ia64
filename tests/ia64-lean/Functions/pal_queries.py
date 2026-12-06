# SPDX-License-Identifier: GPL-2.0-or-later
"""Project model-independent PAL queries and their finite topology choices."""

import ast
import operator
from pathlib import Path
import re
import subprocess

from Decode.check import expression, get_match, uncomment
from Functions.pal_cache_info import generate as cache_info
from Functions.source import CPU, PAL, SYSTEM, check_definition, compact
from SlotControl.reify import fixed, function

HERE = Path(__file__).resolve().parent


def cache_models(root):
    cpu = uncomment((root / "target/ia64/cpu.c").read_text(encoding="utf-8"))
    for name, digest in {
        "ia64_cpu_model_class_init": "650de49bdab6e5ea9bdf0d89ca82cd4a8d26c8d49331b110a1f39a9730d93ca0",
        "ia64_cpu_variant_class_init": "b2aef74d781baffb1531e221cac229b94d1c675e5ce11b3c94472a6f7b6b5e5e",
        "ia64_cpu_tukwila_class_init": "dad28e7a5d8df78f40abe56342ce143e683970d473517c20014f3dd0c32f1a32",
    }.items():
        fixed(cpu, name, digest)
    models = dict(re.findall(r"static const IA64CPUModelDef (\w+) = \{(.*?)\n\};",
                             cpu, re.S))
    for model, body in models.items():
        is_merced = ".model = IA64_CPU_MODEL_MERCED," in body
        is_split = ".is_montecito = true," in body
        if is_merced and is_split:
            raise ValueError(f"Inconsistent PAL cache topology for {model}")
    if not models:
        raise ValueError("Unable to locate IA-64 cache topology profiles")
    return cpu


def clock_profiles(cpu):
    operators = {ast.Mult: operator.mul, ast.Div: operator.floordiv}

    def evaluate(expr):
        def evaluate_node(node):
            if isinstance(node, ast.Constant) and type(node.value) is int:
                return node.value
            if isinstance(node, ast.BinOp) and type(node.op) in operators:
                return operators[type(node.op)](evaluate_node(node.left), evaluate_node(node.right))
            raise ValueError(f"Unexpected PAL frequency expression: {expr}")

        return evaluate_node(ast.parse(re.sub(r"(?<=\d)[UL]+\b", "", expr.strip()),
                                       mode="eval").body)

    variant = r"IA64_(?:SINGLE_CORE|MONTVALE|TUKWILA)_VARIANT"
    macros = re.findall(rf"^#define {variant}\([^\n]+", cpu.replace("\\\n", " "), re.M)
    calls = re.findall(rf"^{variant}\([^;]+;", cpu, re.M)
    cpp = subprocess.run(["cc", "-E", "-P", "-x", "c", "-"],
                         input="\n".join(macros + calls), text=True, capture_output=True, check=True)
    declarations = re.sub(r"^#define [^\n]+$", "", cpu.replace("\\\n", " "), flags=re.M)
    records = dict(re.findall(
        r"static const IA64CPU(?:Model|Variant)Def (\w+) = \{(.*?)\};",
        declarations + "\n" + cpp.stdout, re.S))
    type_table = get_match(r"static const TypeInfo ia64_cpu_type_info\[\] = \{(.*?)\n\};",
                           cpu, "IA-64 registered CPU types")[1]
    rows = {}
    for row in re.findall(r"\{(.*?)\}", type_table, re.S):
        name = re.search(r'\.name = IA64_CPU_TYPE_NAME\("([^"]+)"\)', row)
        if name is None:
            if ".name = TYPE_IA64_CPU," not in row or ".abstract = true" not in row:
                raise ValueError("Unexpected IA-64 CPU type entry")
            continue
        if name[1] in rows:
            raise ValueError(f"Duplicate IA-64 CPU type {name[1]}")
        rows[name[1]] = row

    def reference_clock(name):
        visited = set()
        while name not in visited:
            visited.add(name)
            row = rows[name]
            model = get_match(r"\.class_data = &(\w+),", row, "IA-64 CPU model data")[1]
            base = re.search(r"\.frequency_base_hz\s*=\s*([^,]+),", records[model])
            if base:
                return evaluate(base[1])
            name = get_match(r'\.parent = IA64_CPU_TYPE_NAME\("([^"]+)"\)', row,
                             "PAL reference-clock parent")[1]
        raise ValueError("Cycle in PAL clock profile inheritance")

    profiles = []
    for name, row in rows.items():
        if ".abstract = true" in row:
            continue
        record = get_match(r"\.class_data = &(\w+),", row, "IA-64 concrete model data")[1]
        init = get_match(r"\.class_init = (\w+),", row, "IA-64 concrete model initializer")[1]
        if init not in {"ia64_cpu_model_class_init", "ia64_cpu_variant_class_init",
                        "ia64_cpu_tukwila_class_init"}:
            raise ValueError(f"Unexpected clock profile setup for {name}")
        if name == "merced-800" and (record != "ia64_cpu_model_merced" or
                                     init != "ia64_cpu_model_class_init" or
                                     ".parent = TYPE_IA64_CPU," not in row):
            raise ValueError("Unexpected Merced 800 CPU class registration")
        body = records[record]
        reference = reference_clock(name)
        itc_hz = evaluate(get_match(r"\.itc_frequency_hz\s*=\s*([^,]+),", body,
                                    f"ITC frequency for {name}")[1])
        ratios = []
        for kind in ("processor", "bus", "itc"):
            n, d = get_match(rf"\.{kind}(?:_frequency)?_ratio\s*=\s*"
                             r"IA64_FREQUENCY_RATIO\s*\(([^,]+),\s*([^,]+)\)\s*,",
                             body, f"{kind} ratio for {name}").groups()
            numerator, denominator = evaluate(n), evaluate(d)
            if not (0 < numerator < 2**32 and 0 < denominator < 2**32):
                raise ValueError(f"Invalid PAL ratio for {kind} on {name}")
            actual = re.search(rf"\.(?:pal_)?{kind}_frequency_hz\s*=\s*([^,]+),", body)
            nominal = reference * numerator // denominator
            if actual and evaluate(actual[1]) != nominal:
                raise ValueError(f"PAL ratio disagrees with declared {kind} rate on {name}")
            ratios += [numerator, denominator]
        profiles.append((name, reference, itc_hz, ratios))
    if not profiles:
        raise ValueError("No concrete PAL clock profiles")
    return profiles


def generate(root, values):
    model_source = cache_models(root)
    get_match(r"(?m)^#define IA64_FREQUENCY_RATIO\(numerator, denominator\) \\\n"
              r"    \(\(\(uint64_t\)\(numerator\) << 32\) \| \(denominator\)\)$",
              model_source, "PAL ratio packing")
    get_match(r"^DEFINE_TYPES\(ia64_cpu_type_info\)$", model_source, "IA-64 CPU registration")
    profiles = clock_profiles(model_source)
    itc_source = uncomment((root / "target/ia64/arch/interrupt.c").read_text(encoding="utf-8"))
    fixed(itc_source, "ia64_itc_sync", "628a7240fc4c64adc9d8d2edd1f3f5482d86de77469d38ad5b42a05961ff83bf")
    pal = uncomment((root / PAL).read_text(encoding="utf-8"))
    cpu = uncomment((root / CPU).read_text(encoding="utf-8"))
    if compact(function(cpu, "ia64_env_cpu_class")) != (
        "returncontainer_of(env_cpu(env)->cc,IA64CPUClass,parent_class);"
    ):
        raise ValueError("Unexpected IA-64 PAL CPU class lookup")
    system = uncomment((root / SYSTEM).read_text(encoding="utf-8"))
    dispatch = compact(function(pal, "ia64_pal_dispatch"))
    for name, index in (("CACHE_SUMMARY", 4), ("DEBUG_INFO", 11), ("FREQ_RATIOS", 14)):
        get_match(rf"^#define PAL_{name}\s+0x{index:04X}$", pal, f"PAL {name} selector")
        if f"casePAL_{name}:pal_{name.lower()}(env);break;" not in dispatch:
            raise ValueError(f"Unexpected PAL {name} dispatch")
    fixed(pal, "pal_cache_summary", "e9d4a6104f30cd12fa1a59ebba9be950653aca19d3d3469ee822414d90eeb932")
    fixed(pal, "pal_debug_info", "5430c68575b25062667c0ab82bb799c93fc68e676aee4cafccca66282cd3a3a3")
    fixed(pal, "pal_freq_ratios", "8168af66132119df0e2df66295b4d021641e689b85b379ec46b7c200aa62c5bc")
    # The per-model cache descriptor accepts both I/D at L1, a split
    # L2 only for Montecito-family CPUs, and one unified L3 for every model.
    cache_selector = fixed(pal, "pal_cache_info_for_model",
                           "fec97e4a743f06cdd1260d53c86fa654b2e00dea023db74d7d987bf232f656a0")
    counts = []
    for bank in ("ibr", "dbr"):
        macro = f"IA64_{bank.upper()}_IMPLEMENTED_COUNT"
        count = int(get_match(rf"^#define {macro}\s+(\d+)$", cpu, macro)[1])
        if count < 8 or count % 2:
            raise ValueError(f"Invalid consecutive debug register pairing for {bank}")
        check_definition(system, f"ia64_system_read_{bank}", "uint64_t",
                         "CPUIA64State *env, uint32_t index", f"""
            index &= 0xff;
            if (index >= {macro}) {{
                return 0;
            }}
            return env->{bank}[index];
        """)
        counts.append(count // 2)
    rows = {}
    for name, reference, itc, ratios in profiles:
        fields = ", ".join(f"⟨{n}, {d}⟩" for n, d in zip(ratios[::2], ratios[1::2], strict=True))
        rows[name] = f"⟨{reference}, {itc}, {fields}⟩"
    if "merced-800" not in rows:
        raise ValueError("Missing Merced 800 PAL frequency profile")
    replacements = {
        "CLOCK_PROFILES": "[\n    " + ",\n    ".join(
            f'( "{name}", {profile} )' for name, profile in rows.items()) + "\n  ]",
        "MERCED_800_CLOCK_PROFILE": rows["merced-800"],
        "PSR_RI_MASK": expression(values["IA64_PSR_RI_MASK"], {}),
        "INSTRUCTION_PAIRS": str(counts[0]),
        "DATA_PAIRS": str(counts[1]),
    }
    text = (HERE / "PalQueries.lean.inc").read_text(encoding="utf-8")
    return (re.sub(r"@([^@]+)@", lambda match: replacements[match[1]], text)
            + cache_info(pal, dispatch, cache_selector))
