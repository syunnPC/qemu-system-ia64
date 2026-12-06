# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the AR and CR translation guards to the generator's source."""

from pathlib import Path
import re

from Integer.check import require
from SlotControl import check
from SlotControl.reify import fixed

HERE = Path(__file__).resolve().parent
VALIDATORS = ("validate_ar_access", "validate_cr_access")


def cpuid_features(root, header):
    bits = {}
    for name in ("LB", "AO", "RU"):
        match = re.search(rf"(?m)^#define IA64_CPUID4_{name}\s+\(1ULL << (\d+)\)", header)
        require(match is not None, f"missing CPUID feature bit {name}")
        position = int(match[1])
        require(position < 64, f"out-of-range CPUID feature bit {name}")
        bits[f"IA64_CPUID4_{name}"] = position
    cpu = check.load(root, "target/ia64/cpu.c")
    assignment = r"\bcpuid_features\s*([|&^+\-*/]?=)\s*([^,;]+)[,;]"
    for source in (root / "target/ia64").rglob("*"):
        if source.suffix in {".c", ".h"} and source != root / "target/ia64/cpu.c":
            require(re.search(assignment, check.load(root, source.relative_to(root))) is None,
                    f"unexpected model feature producer in {source.relative_to(root)}")
    assignments = re.findall(assignment, cpu)
    require(all(op == "=" for op, _ in assignments), "unexpected update to model CPU features")
    config = [value for _, value in assignments]
    require(config.count("model->cpuid_features") == 1,
            "changed CPU class feature copy")
    source_values = set(config) - {"model->cpuid_features"}
    values = set()
    for value in source_values:
        tokens = [flag.strip() for flag in value.split("|")]
        require(all(token == "0" or token in bits for token in tokens),
                f"unhandled CPU feature producer {value}")
        mask = 0
        for token in tokens:
            if token != "0":
                mask |= 1 << bits[token]
        values.add(mask)
    require(len(values) == 3, "changed set of model CPU feature masks")
    return sorted(values), bits["IA64_CPUID4_RU"]


def generate(root):
    translator = check.load(root, "target/ia64/translate/translate.c")
    for name, digest in (
        ("ia64_reserved_ar_for_unit", "ab46b92531018b87ca1c2f7b436524896895967b89bf8bbeaa9d459a7d73bae6"),
        ("ia64_insn_has_reserved_ar", "77ae67d6e442b84ec6c568dd09fb882ac68faaf282276f4a167b66b3bbdeb5b6"),
        ("ia64_reserved_cr", "76abef4499540c6382cdbbc63c947f11db04095450cd3925d9e69098093166a6"),
        ("ia64_cr_is_read_only", "d807bbc3755adf0a8853728e776055164a2ac00f3e1b7d5e105cdef1cdd8c5ec"),
        ("ia64_ar_access_reads_clock", "67421d20caf6179b379d87268e51201f8b8db1a8aaa9546a629487ee68c9ec62"),
        ("ia64_cr_write_reads_clock", "06cf871351f2e13663889ec2ee165902d25a3fc8f742c1941755e9643aae8f3c"),
        ("ia64_gen_validate_ar_access", "e4b804a18870cfeb02dccf69e56369f1c4624c9f614b7107db834e869ae96ac1"),
        ("ia64_gen_validate_cr_access", "11b81337fb97e3a858720b2be7fa5be55071f46aedb17033168c1f320b45d861"),
    ):
        fixed(translator, name, digest)
    generator = check.load(root, "target/ia64/translate/gen-system.c")
    fixed(generator, "ia64_cr_write_requires_tb_exit",
          "84be3612535653b9330e770dea8469e015dcc69a245b47375b31f681c2e85473")
    header = check.load(root, "target/ia64/cpu.h")
    registers = {
        "AR_KR0": 0, "AR_KR7": 7, "AR_RSC": 16, "AR_BSPSTORE": 18,
        "AR_RNAT": 19, "AR_CFLG": 27, "AR_FPSR": 40, "AR_ITC": 44,
        "AR_RUC": 45, "AR_PFS": 64,
        "CR_ITM": 1, "CR_IVA": 2, "CR_PTA": 8, "CR_SAPIC_IVR": 65,
        "CR_SAPIC_TPR": 66, "CR_SAPIC_EOI": 67, "CR_SAPIC_IRR0": 68,
        "CR_SAPIC_IRR1": 69, "CR_SAPIC_IRR2": 70, "CR_SAPIC_IRR3": 71,
        "CR_ITV": 72, "CR_CMCV": 74,
    }
    for name, number in registers.items():
        require(re.search(rf"\bIA64_{name}\s*=\s*{number}\s*,", header) is not None,
                f"changed register selector {name}")
    masks, ru = cpuid_features(root, header)
    models = f"def cModelCpuidFeatures : List (BitVec 64) := {masks}"
    return (HERE / "SystemRegisterGuards.lean.inc").read_text(encoding="utf-8").replace(
        "@MODELS@", models).replace("@RU@", str(ru))
