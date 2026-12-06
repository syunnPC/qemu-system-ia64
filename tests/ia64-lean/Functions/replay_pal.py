#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Replay PAL callers and the assembled firmware continuation."""

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=Path(__file__).resolve().parents[3])
    parser.add_argument("qemu", type=Path)
    args = parser.parse_args()
    root = args.source_root.resolve()
    qemu = str(args.qemu.resolve())
    sys.path.insert(0, str(root / "tests/unit"))
    from ia64 import encoding as e

    source = (root / "roms/ia64-firmware/entry.S").read_text()
    section = source.split('.section .text.pal_proc_entry, "ax"', 1)[1].split(
        ".size pal_proc_entry, . - pal_proc_entry", 1)[0]
    with tempfile.TemporaryDirectory() as work:
        asm = Path(work) / "entry.S"
        obj = Path(work) / "entry.o"
        raw = Path(work) / "entry.bin"
        asm.write_text('.section .text.pal_proc_entry, "ax"\n' + section)
        subprocess.run(["ia64-linux-gnu-as", "-o", obj, asm], check=True)
        subprocess.run(["ia64-linux-gnu-objcopy", "-O", "binary", "-j",
                        ".text.pal_proc_entry", obj, raw], check=True)
        data = raw.read_bytes()
    if len(data) != 32:
        raise ValueError("PAL trampoline must occupy two bundles")
    portal = []
    for offset in (0, 16):
        word = int.from_bytes(data[offset:offset + 16], "little")
        portal.append((e.PAL_PROC_ENTRY + offset, word & 31,
                       *((word >> (5 + 41 * slot)) & ((1 << 41) - 1)
                         for slot in range(3))))

    mask = (1 << 64) - 1
    static = [(i, (0, 0, 0), -1) for i in (44, 45, 48, 49, 50, 51)]
    static.extend([(3, (2, 3, 1), 0), (3, (-1, 0, 7), 0), (3, (3, 2, 0), -2),
                   (22, (0, 0, 0), 0), (22, (1, 0, 0), -2)])
    static_virtual = [(i, -1) for i in (44, 48, 49, 51)] + [(22, 0)]

    for cpu in ("merced", "madison", "montecito", "tukwila"):
        for index, arguments, status in static:
            bundles = [
                (0x10, 1, e.nop_m(), e.addl(28, index, 0), e.addl(21, 0x80, 0)),
                (0x20, 1, e.nop_m(), e.mov_br_gr(0, 21), e.addl(4, 0x33, 0)),
                (0x30, 1, e.nop_m(), e.addl(8, 55, 0), e.addl(9, 56, 0)),
                (0x40, 1, e.nop_m(), e.addl(10, 57, 0), e.addl(11, 58, 0)),
                (0x50, 1, e.nop_m(), e.addl(29, arguments[0], 0), e.addl(30, arguments[1], 0)),
                (0x60, 0x11, e.nop_m(), e.addl(31, arguments[2], 0), e.br_cond(0x60, e.PAL_PROC_ENTRY)),
                (0x80, 0x11, e.nop_m(), e.addl(12, 0x77, 0), e.br_cond(0x80, 0x90)),
                (0x90, 0x11, e.nop_m(), e.nop_i(), e.br_cond(0x90, 0x90)),
                *portal,
            ]
            expected = {"ip": 0x90, "exception": 0, "r4": 0x33, "r8": status & mask,
                        "r9": 0, "r10": 0, "r11": 0, "r12": 0x77}
            e.run_program(qemu, bundles, expected=expected, cpu=cpu, timeout=6,
                          name=f"static PAL {index} on {cpu}")
            print(f"PASS {cpu} static PAL {index} args={arguments} status={status}", flush=True)

        for index, status in static_virtual:
            target_psr = (1 << 13) | (1 << 17) | (1 << 27) | (1 << 36) | (1 << 44)
            translation_setup = [
                (0x10, *e.movl_mlx(18, 0x661)),
                (0x20, *e.movl_mlx(19, 0x100661)),
                (0x30, *e.movl_mlx(20, target_psr)),
                (0x40, 1, e.nop_m(), e.addl(21, 0x30, 0), e.addl(22, 0x4000, 0)),
                (0x50, 1, e.mov_m_gr_cr(21, 21), e.addl(23, 0x8000, 0), e.nop_i()),
                (0x60, 1, e.mov_m_gr_cr(22, 20), e.addl(24, 1, 0), e.nop_i()),
                (0x70, 1, e.itr_i(0, 18), e.nop_i(), e.nop_i()),
                (0x80, 1, e.itr_d(0, 18), e.nop_i(), e.nop_i()),
                (0x90, 1, e.mov_m_gr_cr(23, 20), e.nop_i(), e.nop_i()),
                (0xa0, 1, e.itr_i(24, 19), e.nop_i(), e.nop_i()),
                (0xb0, 1, e.itr_d(24, 19), e.nop_i(), e.nop_i()),
                (0xc0, 1, e.srlz_i(), e.nop_i(), e.nop_i()),
                (0xd0, 1, e.nop_m(), e.addl(25, 0x4110, 0), e.addl(21, 0x4150, 0)),
                (0xe0, 1, e.nop_m(), e.mov_br_gr(0, 21), e.nop_i()),
                *e.rfi_to_gr(0xf0, 20, 25),
            ]
            bundles = [
                *translation_setup,
                (0x110, 1, e.nop_m(), e.addl(28, index, 0), e.addl(4, 0x33, 0)),
                (0x120, 1, e.nop_m(), e.addl(8, 55, 0), e.addl(9, 56, 0)),
                (0x130, 1, e.nop_m(), e.addl(10, 57, 0), e.addl(11, 58, 0)),
                (0x140, 0x11, e.nop_m(), e.nop_i(), e.br_cond(0x4140, 0x8060)),
                (0x150, 0x11, e.nop_m(), e.addl(12, 0x77, 0), e.br_cond(0x4150, 0x4160)),
                (0x160, 0x11, e.nop_m(), e.nop_i(), e.br_cond(0x4160, 0x4160)),
                *portal,
            ]
            expected = {"ip": 0x4160, "exception": 0, "r4": 0x33, "r8": status & mask,
                        "r9": 0, "r10": 0, "r11": 0, "r12": 0x77}
            e.run_program(qemu, bundles, expected=expected, cpu=cpu, timeout=6,
                          name=f"virtual static PAL {index} on {cpu}")
            print(f"PASS {cpu} virtual static PAL {index}", flush=True)

        # The unsupported implementation has no intervening allocation.
        # A real br.call creates the overlapping output frame; the firmware
        # must restore the caller's CFM and its two local register values.
        for virtual, indices in (
            (False, (259, 260, 262, 263, 276, 277)),
            (True, (262, 263, 265, 266, 267, 268, 269, 270, 271, 272, 276)),
        ):
            first = 0x110 if virtual else 0x10
            bias = 0x4000 if virtual else 0
            entry = 0x8060 if virtual else e.PAL_PROC_ENTRY
            for index in indices:
                branch = first + 0x50
                ret = branch + 0x10
                terminal = ret + 0x10
                bundles = [
                    *(translation_setup if virtual else []),
                    (first, 1, e.nop_m(), e.alloc(20, 6, 2, 0, 0), e.nop_i()),
                    (first + 0x10, 1, e.nop_m(), e.addl(32, 0x123, 0), e.addl(33, 0x456, 0)),
                    (first + 0x20, 1, e.nop_m(), e.addl(34, index, 0), e.addl(28, index, 0)),
                    (first + 0x30, 1, e.nop_m(), e.addl(35, 0, 0), e.addl(36, 0, 0)),
                    (first + 0x40, 1, e.nop_m(), e.addl(37, 0, 0), e.addl(8, 37, 0)),
                    (branch, 0x11, e.nop_m(), e.nop_i(),
                     e.br_call(0, bias + branch, entry)),
                    (ret, 1, e.nop_m(), e.adds(12, 0, 32), e.adds(13, 0, 33)),
                    (terminal, 0x11, e.nop_m(), e.nop_i(),
                     e.br_cond(bias + terminal, bias + terminal)),
                    *portal,
                ]
                expected = {"ip": bias + terminal, "exception": 0, "r8": mask, "r9": 0,
                            "r10": 0, "r11": 0, "r12": 0x123, "r13": 0x456,
                            "cfm_sof": 6, "cfm_sol": 2}
                kind = "virtual" if virtual else "physical"
                e.run_program(qemu, bundles, expected=expected, cpu=cpu, timeout=6,
                              name=f"{kind} resident stacked PAL {index} on {cpu}")
                print(f"PASS {cpu} {kind} resident stacked PAL {index}", flush=True)


if __name__ == "__main__":
    main()
