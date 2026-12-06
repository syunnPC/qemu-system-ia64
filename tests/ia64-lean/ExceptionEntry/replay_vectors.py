#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Guest oracles for SDM interruption state with a relocated IVA."""

import argparse
from pathlib import Path
import sys


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "unit"))

from ia64 import encoding as e
from ia64.state import ExpectedBits


IVA = 0x10000
ENTRY = 0x1000
FAULT = ENTRY + 0x60
COLLECTION = 1 << 13
ADDRESS = 0x180001
IMMEDIATE = 0x12345

# SDM 2.3, Volume 2, pp. 2:179, 2:185, 2:201 and Table 8-2.
BREAK_VECTOR = IVA + 0x2c00
NESTED_VECTOR = IVA + 0x1400
UNALIGNED_VECTOR = IVA + 0x5a00
EI1 = 1 << 41
READ_WRITE = (1 << 34) | (1 << 33)


def m(address, insn):
    return address, 0x01, insn, e.nop_i(), e.nop_i()


def setup(psr):
    return [
        (ENTRY, *e.movl_mlx(2, IVA)),
        m(ENTRY + 0x10, e.mov_m_gr_cr(2, 2)),
        (ENTRY + 0x20, *e.movl_mlx(3, ADDRESS)),
        (ENTRY + 0x30, *e.movl_mlx(4, psr)),
        m(ENTRY + 0x40, e.mov_gr_psr_full(4)),
        m(ENTRY + 0x50, e.srlz_d()),
    ]


def capture(vector, controls):
    bundles = [m(vector + 16 * i, e.mov_m_cr_gr(20 + i, control))
               for i, control in enumerate(controls)]
    terminal = vector + 16 * len(controls)
    bundles.append((terminal, 0x11, e.nop_m(), e.nop_i(), e.br_cond(terminal, terminal)))
    return bundles, terminal


def fixtures():
    break_slot = (FAULT, 0x09, e.nop_m(), e.break_m(IMMEDIATE), e.nop_i())
    common_break = {"r20": FAULT, "r21": ExpectedBits(EI1 | COLLECTION, EI1 | COLLECTION),
                    "r22": EI1, "r23": IMMEDIATE}
    handler, terminal = capture(BREAK_VECTOR, (19, 16, 17, 24))
    yield "relocated-break-slot1", [*setup(COLLECTION), break_slot, *handler], {
        **common_break, "ip": terminal, "fault_ip": FAULT, "fault_code": e.IA64_EXCP_BREAK,
    }

    handler, terminal = capture(UNALIGNED_VECTOR, (19, 17, 20))
    yield "relocated-unaligned-semaphore", [
        *setup(COLLECTION), m(FAULT, e.cmp8xchg16_acq(8, 3, 0)), *handler,
    ], {
        "ip": terminal, "fault_ip": FAULT, "fault_code": e.IA64_EXCP_UNALIGNED,
        "r20": FAULT, "r21": READ_WRITE, "r22": ADDRESS, "r8": 0,
    }

    # Start in the Break handler, write the original IFA, then fault while
    # collection is disabled. The nested vector must preserve the outer state.
    inner = BREAK_VECTOR + 0x40
    handler, terminal = capture(NESTED_VECTOR, (19, 16, 17, 24, 20))
    yield "relocated-nested-tlb-preserves-break", [
        *setup(COLLECTION), break_slot,
        m(BREAK_VECTOR, e.mov_m_gr_cr(3, 20)),
        m(BREAK_VECTOR + 0x10, e.ssm(1 << 17)),
        m(BREAK_VECTOR + 0x20, e.srlz_d()),
        (BREAK_VECTOR + 0x30, *e.movl_mlx(5, 0x580000)),
        m(inner, e.ld8(8, 5)),
        *handler,
    ], {
        **common_break, "ip": terminal,
        "fault_code": 9, "r24": ADDRESS,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.output is not None:
        args.output.mkdir(parents=True, exist_ok=True)
    for label, bundles, expected in fixtures():
        result = e.run_program(str(args.qemu.resolve()), bundles, entry=ENTRY,
                               expected=expected, name=label)
        if args.output is not None:
            (args.output / f"{label}.registers").write_text(result.register_output)
        print(f"{label}: vector entry, fault location and handler control registers passed")


if __name__ == "__main__":
    main()
