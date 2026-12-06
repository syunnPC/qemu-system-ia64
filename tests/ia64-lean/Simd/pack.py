# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift and verify the PACK pure helper selected by the TCG emitter."""

from Functions.source import check_definition
from Integer.check import require
from SlotControl.check import load
from SlotControl.reify import fixed

FORMS = {
    "PACK2_SSS": (".iMajorSeven .i2 1 2 2 (some 0)", 16, False),
    "PACK2_USS": (".iMajorSeven .i2 1 2 0 (some 0)", 16, True),
    "PACK4_SSS": (".iMajorSeven .i2 2 2 2 (some 0)", 32, False),
}

DISPATCH_DIGEST = "ea9e33c8c87bca3fd1067b956e5b31ec90df2fd27904e8b4196638f8d3cc91a8"


def generate(root):
    source = load(root, "target/ia64/arch/simd-ops.c")
    check_definition(source, "simd_lane", "uint64_t", "uint64_t value, int index, int bits",
                     "return (value >> (index * bits)) & (((uint64_t)1 << bits) - 1);")
    fixed(source, "simd_signed_lane",
          "57a35980a9e47a7088721ec0709ea248616aed661a66a43ef6b4382a303bf145")
    fixed(source, "ia64_simd_pack_value",
          "6ee07fd77701641854165918bb6666bb2c67057b0a2ec3cd6acee2e406ae83f4")
    check_definition(load(root, "target/ia64/helper/helper-simd.c"), "helper_simd_pack",
                     "uint64_t", "uint32_t op_sel, uint64_t a, uint64_t b",
                     "return ia64_simd_pack_value(op_sel, a, b);")
    abi = "DEF_HELPER_FLAGS_3(simd_pack, TCG_CALL_NO_RWG_SE, i64, i32, i64, i64)"
    require(abi in load(root, "target/ia64/helper.h").splitlines(), "Changed PACK helper ABI")
    forms = []
    for name, (_, source_width, unsigned) in FORMS.items():
        name = name.lower()
        width = source_width // 2
        count = 64 // source_width
        limits = (0, (1 << width) - 1) if unsigned else (-(1 << (width - 1)), (1 << (width - 1)) - 1)
        low, high = (f"({value} : BitVec 64)" for value in limits)
        clip = (
            f"if x.slt 0 then 0 else if {high} < x then {high} else x"
            if unsigned else f"if {high}.slt x then {high} else if x.slt {low} then {low} else x"
        )
        low_narrow, high_narrow = (f"({value} : BitVec {source_width})" for value in limits)
        # The helper's signed right shift sign-extends after its unsigned extraction.
        # A left shift by 64 - source_width discards all bits above the lane.
        c_lanes = []
        sdm_lanes = []
        for source_index, source in enumerate(("a", "b")):
            for lane in range(count):
                shift = lane * source_width
                output_shift = (source_index * count + lane) * width
                c_lanes.append(f"((tcg_{name}_clip ((({source} >>> ({shift} : Nat)) <<< "
                               f"({64 - source_width} : Nat)).sshiftRight {64 - source_width}) "
                               f"&&& {(1 << width) - 1}) <<< ({output_shift} : Nat))")
                sdm_lanes.append(f"(sdm_{name}_lane ({source}.extractLsb' {shift} {source_width}))")
        lane_or = " |||\n  ".join(c_lanes)
        lane_concat = " ++\n  ".join(reversed(sdm_lanes))
        forms.append(f"""
-- Intel SDM Vol. 3, PACK and Table 2-42. Limits apply to signed inputs.
private def tcg_{name}_clip (x : BitVec 64) : BitVec 64 :=
  {clip}

private def sdm_{name}_lane (x : BitVec {source_width}) : BitVec {width} :=
  (if x.slt {low_narrow} then {low_narrow}
   else if {high_narrow}.slt x then {high_narrow} else x).extractLsb' 0 {width}

def tcg_{name} (a b : BitVec 64) : BitVec 64 :=
  {lane_or}

def sdm_{name} (a b : BitVec 64) : BitVec 64 :=
  {lane_concat}

theorem {name} (a b : BitVec 64) : tcg_{name} a b = sdm_{name} a b := by
  unfold tcg_{name} sdm_{name} tcg_{name}_clip sdm_{name}_lane
  bv_decide
""")
    return "\n".join(forms)
