# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the PMPY2 and PMPYSHR2 TCG helper paths."""

from pathlib import Path

from Functions.source import check_definition
from Integer.check import require
from SlotControl.check import load
from SlotControl.reify import fixed

FORMS = {
    "PMPY2_L": ".iMajorSeven .i2 1 2 3 (some 3)",
    "PMPY2_R": ".iMajorSeven .i2 1 2 1 (some 3)",
    "PMPYSH2": ".iMajorSeven .i1 1 0 3 none",
    "PMPYSH2_U": ".iMajorSeven .i1 1 0 1 none",
}

DISPATCH_DIGEST = "178768b2b15b7782a92c21c980ed19e3a2dbf3c59535c8338591ff5de752071c"


def generate(root):
    source = load(root, "target/ia64/arch/simd-ops.c")
    check_definition(source, "simd_lane", "uint64_t", "uint64_t value, int index, int bits",
                     "return (value >> (index * bits)) & (((uint64_t)1 << bits) - 1);")
    fixed(source, "simd_pmpy2_result",
          "3a3d8e131238a36f0dce86f070e6712481a63aad8c66a4cb0e1ca63392c3b08d")
    fixed(source, "ia64_simd_pmpy_value",
          "562b08c005c92c459403e668651bc7bd34dd32630c625ffa946b63b450b9d1d0")
    check_definition(load(root, "target/ia64/helper/helper-simd.c"), "helper_simd_pmpy",
                     "uint64_t", "uint32_t op_sel, uint64_t a, uint64_t b, uint32_t shift",
                     "return ia64_simd_pmpy_value(op_sel, a, b, shift);")
    abi = "DEF_HELPER_FLAGS_4(simd_pmpy, TCG_CALL_NO_RWG_SE, i64, i32, i64, i64, i32)"
    require(abi in load(root, "target/ia64/helper.h").splitlines(), "Changed PMPY helper ABI")
    return Path(__file__).with_name("Pmpy.lean.inc").read_text(encoding="utf-8")
