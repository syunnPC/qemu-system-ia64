#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check selected IA-64 TCG ordering paths in a two-vCPU QEMU run."""

import argparse
from pathlib import Path
import re
import sys
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests/unit"))

from ia64 import runner
from ia64.cases_memory_nat import (
    test_cloop_fill_st1_cross_page_range,
    test_cmpxchg4_full_ar_ccv_compare,
)
from ia64.encoding import (
    cmpxchg4_acq,
    cmpxchg_rel,
    run_program,
    st1_postinc,
    store_mem_postinc,
)


HOST_LOAD_BARRIER = {"amd64": "", "aarch64": "mb seq:rr\n"}
RELEASE = "mb rel:rw+ww"


def elf_host(path):
    with path.open("rb") as source:
        header = source.read(20)
    if len(header) < 20 or header[:4] != b"\x7fELF" or header[5] != 1:
        raise ValueError("expected a little-endian QEMU ELF (supply --host-elf for a launcher)")
    host = {62: "amd64", 183: "aarch64"}.get(int.from_bytes(header[18:20], "little"))
    if host is None:
        raise ValueError("expected an AMD64 or AArch64 QEMU ELF")
    return host


def guest_operations(trace, ip):
    """Yield runs of TCG operations bounded by instruction and block markers."""
    markers = re.compile(r"(?m)^OP(?: after optimization and liveness analysis)?:[ \t]*$"
                         r"|^[ \t]*---- ([0-9a-fA-F]+)[^\n]*$")
    marks = list(markers.finditer(trace))
    for index, marker in enumerate(marks):
        if marker[1] is None or int(marker[1], 16) != ip:
            continue
        end = marks[index + 1].start() if index + 1 < len(marks) else len(trace)
        yield "\n".join(line.strip() for line in trace[marker.end():end].splitlines()
                        if line.strip())


def require_narrow_release(trace, host, ip=0x50, destination="r10"):
    # The guest release fence precedes the split. AArch64 also needs the
    # backend's read/read barrier in the load-only arm.
    name = r"[a-z][a-z0-9]*"
    label = r"\$L\d+"
    dst = re.escape(destination)
    sequence = re.compile(
        rf"^{re.escape(RELEASE)}\n"
        rf"brcond_i64 (?P<ccv>{name}),\$0xffffffff,gtu,(?P<load>{label})\n"
        rf"extrl_i64_i32 (?P<expected>{name}),(?P=ccv)\n"
        rf"extrl_i64_i32 (?P<desired>{name}),{name}\n"
        rf"call atomic_cmpxchgl_le,\$0x2,\$1,(?P<result>{name}),env,"
        rf"(?P<address>{name}),(?P=expected),(?P=desired),\$0x40\n"
        rf"extu_i32_i64 {dst},(?P=result)\n"
        rf"br (?P<join>{label})\n"
        rf"set_label (?P=load)\n"
        rf"{re.escape(HOST_LOAD_BARRIER[host])}"
        rf"qemu_ld_i64 {dst},(?P=address),un\+leul,0\n"
        rf"set_label (?P=join)$", re.M,
    )
    scopes = list(guest_operations(trace, ip))
    if not scopes or any(not (match := sequence.search(scope))
                         or match["load"] == match["join"] for scope in scopes):
        raise ValueError(f"{host} cmpxchg4.rel at {ip:#x}: inconsistent release and excess-CCV load arm")


def require_fused_release(trace):
    sequence = re.compile(rf"^{re.escape(RELEASE)}\nand_i64 psr,[^\n]+\n"
                          r"call cloop_fill_st1,[^\n]+$", re.M)
    if not any(sequence.search(scope) for scope in guest_operations(trace, 0x40)):
        raise ValueError("fused st1.rel: expected release before the fill helper")


def trace_program(qemu, bundles, expected, name, *, log_flags="op"):
    with tempfile.TemporaryDirectory(prefix="ia64-tcg-trace-") as tmp:
        log = Path(tmp) / "op.log"
        base_command = runner._command

        def trace_command(executable, program, **options):
            return base_command(executable, program, **options) + [
                "-accel", "tcg,thread=multi", "-d", log_flags, "-D", str(log),
            ]

        with patch.object(runner, "_command", trace_command):
            run_program(str(qemu), bundles, alat="zero", expected=expected,
                        smp="2", name=name)
        return log.read_text(encoding="utf-8")


def replay(qemu, case, address, old, new, *, expected=None):
    if sum(bundle[0] == address and bundle[2] == old for bundle in case.bundles) != 1:
        raise ValueError(f"{case.name}: expected bundle to patch at {address:#x}")
    bundles = [(bundle[0], bundle[1], new, *bundle[3:]) if bundle[0] == address
               else bundle for bundle in case.bundles]
    return trace_program(qemu, bundles, case.expected if expected is None else expected,
                         case.name)


def check_replays(qemu, *, host_elf=None):
    host = elf_host(host_elf or qemu)
    narrow = replay(qemu, test_cmpxchg4_full_ar_ccv_compare, 0x50,
                    cmpxchg4_acq(10, 3, 6), cmpxchg_rel(2, 10, 3, 6),
                    expected={"ip": 0x80, "r8": 0x40, "r10": 0x40})
    require_narrow_release(narrow, host)
    print(f"MTTCG {host} cmpxchg4.rel: observed release mask and excess-CCV load branch")

    fused = replay(qemu, test_cloop_fill_st1_cross_page_range, 0x40,
                   st1_postinc(2, 4, 1), store_mem_postinc(0x34, 2, 4, 1))
    require_fused_release(fused)
    print("MTTCG fused st1.rel loop: observed release mask before fill helper")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu", type=Path, help="QEMU system IA-64 executable")
    parser.add_argument("--host-elf", type=Path, help="QEMU ELF when using a launcher")
    options = parser.parse_args()
    try:
        check_replays(options.qemu.resolve(), host_elf=options.host_elf)
    except (ValueError, OSError, RuntimeError) as exc:
        raise SystemExit(f"Host litmus replay failed: {exc}") from None
