# SPDX-License-Identifier: GPL-2.0-or-later
"""Reuse source-derived TCG restart, IIPA, and completion-trap effects."""

from pathlib import Path

from SlotControl.reify import lift_debug, lift_group, lift_restart, lift_success, lift_traps

SLOT = Path(__file__).resolve().parent.parent / "SlotControl"


def generate_conversion_slot(translator, cpu_header):
    specification = (SLOT / "Spec.lean").read_text(encoding="utf-8")
    return "\n".join([
        specification.replace("import Std.Tactic.BVDecide\n", ""),
        "namespace IA64Slot",
        lift_restart(translator, cpu_header),
        lift_success(translator, cpu_header),
        lift_traps(translator, cpu_header),
        lift_debug(translator, cpu_header),
        lift_group(translator),
        (SLOT / "Theorems.lean.inc").read_text(encoding="utf-8"),
        "end IA64Slot",
        "",
    ])
