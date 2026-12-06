#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Guest oracles for the eight virtual IA-64 memory-attribute encodings."""

import argparse
import re
from pathlib import Path
import sys
from unittest.mock import patch


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "unit"))

from ia64 import encoding as e, runner


# SDM 2.3 Vol. 2 Table 4-11 and sections 4.4.7–4.4.9.
ATTRS = ("wb", "reserved-software", "reserved-2", "reserved-3",
         "uc", "uce", "wc", "natpage")
PHYS_RAM = 0x400000
PHYS_IOSAPIC = 0x80110000
VIRTUAL = 0xa000000100000000
READ_WRITE_PTE = (1 << 0) | (1 << 5) | (1 << 6) | (3 << 9) | (1 << 52)
PSR_IC_DT = (1 << 13) | (1 << 17)
# The ia64-vpc IOSAPIC uses a 24-input version 0x11 chip.
IOSAPIC_VERSION = (23 << 16) | 0x11


def m(address, op):
    return address, 0x01, op, e.nop_i(), e.nop_i()


def spin(address):
    return address, 0x11, e.nop_m(), e.nop_i(), e.br_cond(address, address)


def program(ma, phys, offset):
    flags = READ_WRITE_PTE | (ma << 2)
    return [
        *e.dtr_setup_bundles(0x10, VIRTUAL, phys, pte_flags=flags),
        (0x70, *e.movl_mlx(2, PSR_IC_DT)),
        m(0x80, e.mov_gr_psr_full(2)),
        m(0x90, e.srlz_d()),
        (0xa0, *e.movl_mlx(3, VIRTUAL + offset)),
        (0xb0, *e.movl_mlx(4, 1)),
    ]


def fault_handler(bundles, vector, *, address, code, pc, read, write):
    # IFA, ISR and IIP are read by the handler, independently of QMP fault_ip.
    return (
        [*bundles, m(vector, e.mov_m_cr_gr(14, 20)),
         m(vector + 0x10, e.mov_m_cr_gr(15, 17)),
         m(vector + 0x20, e.mov_m_cr_gr(16, 19)), spin(vector + 0x30)],
        {"ip": vector + 0x30, "fault_code": code, "r14": address, "r16": pc,
         "r15": ((1 << 34) if read else 0) | ((1 << 33) if write else 0)
                | (0x20 if vector == 0x5600 else 0)},
    )


def fixtures():
    va = VIRTUAL + 0x200
    for ma, label in enumerate(ATTRS):
        if ma in (1, 2, 3):
            bb = program(ma, PHYS_RAM, 0x200)[:5]
            yield label + "-itr", bb, {
                "ip": 0x50, "fault_ip": 0x50, "fault_code": e.IA64_EXCP_RESERVED_REG_FIELD,
                "exception": e.IA64_EXCP_RESERVED_REG_FIELD,
            }, False
            continue
        data = e.raw_bundle(PHYS_RAM + 0x200, 0x11223344, 0)
        bb = [*program(ma, PHYS_RAM, 0x200), data]
        if ma == 7:
            for operation, op, read, write in (
                ("ld4", e.load_mem(2, 8, 3), True, False),
                ("st4", e.st4(3, 4), False, True),
                ("fetchadd4", e.fetchadd4_acq(8, 3, 1), True, True),
            ):
                bundles, expected = fault_handler(
                    [*bb, m(0xc0, op)], 0x5600, address=va, pc=0xc0,
                    code=e.IA64_EXCP_NAT_CONSUMPTION, read=read, write=write)
                yield f"{label}-{operation}", bundles, expected, False
            yield "natpage-control-speculative", [
                *bb, m(0xc0, e.ld8_s(8, 3)), spin(0xd0),
            ], {"ip": 0xd0, "exception": e.IA64_EXCP_NONE, "r8_nat": 1}, False
            continue
        yield f"{label}-ram-ld-st", [
            *bb, m(0xc0, e.load_mem(2, 8, 3)), m(0xd0, e.st4(3, 4)),
            m(0xe0, e.load_mem(2, 9, 3)), spin(0xf0),
        ], {"ip": 0xf0, "r8": 0x11223344, "r9": 1}, False
        for operation, op in (
            ("xchg4", e.xchg(2, 8, 3, 4)),
            ("fetchadd4", e.fetchadd4_acq(8, 3, 1)),
        ):
            if ma == 0:
                yield f"{label}-{operation}", [
                    *bb, m(0xc0, op), m(0xd0, e.load_mem(2, 9, 3)), spin(0xe0),
                ], {"ip": 0xe0, "r8": 0x11223344,
                    "r9": 1 if operation == "xchg4" else 0x11223345}, False
            else:
                # UCE permits exported fetchadd only when the processor and
                # platform provide it. ia64-vpc does not export this operation.
                bundles, expected = fault_handler(
                    [*bb, m(0xc0, op)], 0x5b00, address=va, pc=0xc0,
                    code=32, read=True, write=True)
                yield f"{label}-{operation}", bundles, expected, False

    for label, top in (("wbl", 0), ("uc", 1 << 63)):
        yield f"physical-{label}-ram", [
            (0x10, *e.movl_mlx(3, top | PHYS_RAM | 0x200)),
            (0x20, *e.movl_mlx(4, 0x11223344)),
            m(0x30, e.st4(3, 4)), m(0x40, e.load_mem(2, 8, 3)),
            spin(0x50),
        ], {"ip": 0x50, "r8": 0x11223344}, False

    for ma in (4, 5):
        yield f"{ATTRS[ma]}-iosapic-version", [
            *program(ma, PHYS_IOSAPIC, 0),
            m(0xc0, e.st4(3, 4)),
            m(0xd0, e.addl(3, 0x10, 3)),
            m(0xe0, e.load_mem(2, 8, 3)),
            spin(0xf0),
        ], {"ip": 0xf0, "r8": IOSAPIC_VERSION}, True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    command = runner._command
    failures = 0
    for name, bundles, expected, device in fixtures():
        def record(executable, guest, **options):
            result = command(executable, guest, **options)
            if device:
                result += ["-trace", "enable=memory_region_ops_*"]
            return result + ["-d", "op", "-D", str(args.output / f"{name}.tcg")]
        try:
            with patch.object(runner, "_command", record):
                cpu = "merced" if name.startswith("natpage") else "madison"
                result = e.run_program(str(args.qemu.resolve()), bundles, expected=expected,
                                       name=name, entry=0x10, cpu=cpu)
            (args.output / f"{name}.registers").write_text(result.register_output)
            if device:
                trace = (args.output / f"{name}.tcg").read_text()
                device_ops = re.findall(r"^memory_region_ops_.*cpu 0 .*name 'iosapic'$",
                                        trace, re.M)
                if (len(device_ops) != 2 or
                        not device_ops[0].startswith("memory_region_ops_write") or
                        not device_ops[1].startswith("memory_region_ops_read")):
                    raise ValueError(f"Expected IOSAPIC selector write followed by read: {device_ops}")
                (args.output / f"{name}.mmio").write_text("\n".join(device_ops) + "\n")
            print(f"PASS {name}", flush=True)
        except (RuntimeError, ValueError) as exc:
            failures += 1
            (args.output / f"{name}.failure").write_text(str(exc))
            print(f"FAIL {name}: {str(exc).splitlines()[0]}", flush=True)
    return int(failures != 0)


if __name__ == "__main__":
    raise SystemExit(main())
