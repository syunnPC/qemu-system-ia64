# SPDX-License-Identifier: GPL-2.0-or-later
"""Source projections for pure packed-integer operations and helper adapters."""

from pathlib import Path
import re

from Decode.check import get_match, uncomment
from Functions.source import TCG_HELPERS, check_definition, compact, function

HERE = Path(__file__).resolve().parent
SIMD = "target/ia64/arch/simd-ops.c"
SIMD_HELPER = "target/ia64/helper/helper-simd.c"


def simd_model(root):
    source = uncomment((root / SIMD).read_text(encoding="utf-8"))
    helper = uncomment((root / SIMD_HELPER).read_text(encoding="utf-8"))
    abi = (root / TCG_HELPERS).read_text(encoding="utf-8")
    check_definition(source, "simd_lane", "uint64_t", "uint64_t value, int index, int bits",
                     "return (value >> (index * bits)) & (((uint64_t)1 << bits) - 1);")
    check_definition(source, "ia64_simd_psad1_value", "uint64_t", "uint64_t a, uint64_t b", """
        uint64_t sum = 0;
        for (int i = 0; i < 8; i++) {
            uint64_t left = simd_lane(a, i, 8);
            uint64_t right = simd_lane(b, i, 8);
            sum += left > right ? left - right : right - left;
        }
        return sum;
        """)
    check_definition(source, "ia64_simd_czx_value", "uint64_t", "uint32_t op_sel, uint64_t value", """
        int bits = op_sel <= 1 ? 8 : 16;
        int max_count = 64 / bits;
        int index = max_count;
        if (op_sel == 0 || op_sel == 2) {
            for (int i = max_count - 1; i >= 0; i--) {
                if (simd_lane(value, i, bits) == 0) {
                    index = max_count - 1 - i;
                    break;
                }
            }
        } else {
            for (int i = 0; i < max_count; i++) {
                if (simd_lane(value, i, bits) == 0) {
                    index = i;
                    break;
                }
            }
        }
        return index;
        """)


    # The supported QEMU hosts use two's-complement conversion and arithmetic
    # right shift for the negative int64_t values in this helper.
    check_definition(source, "simd_signed_lane", "int64_t", "uint64_t value, int index, int bits", """
        uint64_t lane = simd_lane(value, index, bits);
        return (int64_t)(lane << (64 - bits)) >> (64 - bits);
        """)
    check_definition(source, "ia64_simd_pcmp_value", "uint64_t",
                     "uint32_t op_sel, uint64_t a, uint64_t b", """
        int bits;
        int lanes;
        uint64_t mask;
        bool is_gt = (op_sel & 1) != 0;
        uint64_t result = 0;
        switch (op_sel) {
        case 0: case 1: bits = 8; break;
        case 2: case 3: bits = 16; break;
        default: bits = 32; break;
        }
        lanes = 64 / bits;
        mask = ((uint64_t)1 << bits) - 1;
        for (int i = 0; i < lanes; i++) {
            uint64_t left = simd_lane(a, i, bits);
            uint64_t right = simd_lane(b, i, bits);
            uint64_t lane;
            if (is_gt) {
                lane = simd_signed_lane(a, i, bits) > simd_signed_lane(b, i, bits) ? mask : 0;
            } else {
                lane = left == right ? mask : 0;
            }
            result |= lane << (i * bits);
        }
        return result;
        """)
    check_definition(source, "ia64_simd_pminmax_value", "uint64_t",
                     "uint32_t op_sel, uint64_t a, uint64_t b", """
        int bits = op_sel <= 1 ? 8 : 16;
        int lanes = 64 / bits;
        bool is_max = op_sel == 0 || op_sel == 2;
        uint64_t result = 0;
        for (int i = 0; i < lanes; i++) {
            uint64_t left = simd_lane(a, i, bits);
            uint64_t right = simd_lane(b, i, bits);
            uint64_t lane;
            if (bits == 16) {
                int64_t signed_left = simd_signed_lane(a, i, bits);
                int64_t signed_right = simd_signed_lane(b, i, bits);
                lane = is_max ? (signed_left > signed_right ? left : right)
                              : (signed_left < signed_right ? left : right);
            } else {
                lane = is_max ? (left > right ? left : right)
                              : (left < right ? left : right);
            }
            result |= lane << (i * bits);
        }
        return result;
        """)
    mux = function(source, "ia64_simd_mux_value", "uint64_t",
                   "uint32_t op_sel, uint64_t value, uint32_t imm")
    declarations, mux_body = get_match(
        r"\s*static const uint8_t mux1_perms\[16\]\[8\] = \{(.*?)\};(.*)",
        mux, "mux byte permutation table", full=True).groups()
    rows = [[0] * 8 for _ in range(16)]
    seen = set()
    while declarations.strip():
        row = get_match(r"^\s*\[(0x[\da-f]+)\]\s*=\s*\{([0-7, ]+)\},",
                        declarations, "mux byte permutation row")
        indices = [int(index) for index in row[2].split(",")]
        index = int(row[1], 16)
        if index >= 16 or index in seen or len(indices) != 8 or any(i > 7 for i in indices):
            raise ValueError("out-of-range mux byte permutation")
        seen.add(index)
        rows[index] = indices
        declarations = declarations[row.end():]
    expected_mux = """
        uint64_t result = 0;
        if (op_sel == 0) {
            const uint8_t *permutation = mux1_perms[imm & 0xf];
            for (int i = 0; i < 8; i++) {
                result |= simd_lane(value, permutation[i], 8) << (i * 8);
            }
        } else {
            for (int i = 0; i < 4; i++) {
                int lane = (imm >> (i * 2)) & 3;
                result |= simd_lane(value, lane, 16) << (i * 16);
            }
        }
        return result;
        """
    if compact(mux_body) != compact(expected_mux):
        raise ValueError("unrecognized body for ia64_simd_mux_value")
    mux_table = "#[" + ", ".join(f"#{row}" for row in rows) + "]"
    for name, sig, args, types in (
        ("psad1", "uint64_t a, uint64_t b", "a, b", "i64, i64"),
        ("czx", "uint32_t op_sel, uint64_t value", "op_sel, value", "i32, i64"),
        ("pcmp", "uint32_t op_sel, uint64_t a, uint64_t b", "op_sel, a, b", "i32, i64, i64"),
        ("pminmax", "uint32_t op_sel, uint64_t a, uint64_t b", "op_sel, a, b", "i32, i64, i64"),
        ("mux", "uint32_t op_sel, uint64_t value, uint32_t imm", "op_sel, value, imm", "i32, i64, i32"),
    ):
        check_definition(helper, f"helper_simd_{name}", "uint64_t", sig,
                         f"return ia64_simd_{name}_value({args});")
        declaration = f"DEF_HELPER_FLAGS_{len(types.split(','))}(simd_{name}, TCG_CALL_NO_RWG_SE, i64, {types})"
        get_match(rf"^{re.escape(declaration)}$", abi, f"TCG ABI for {name}")
    return (HERE / "SimdLift.lean.inc").read_text(encoding="utf-8").replace("@MUX_TABLE@", mux_table)
