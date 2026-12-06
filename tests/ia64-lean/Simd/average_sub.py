# SPDX-License-Identifier: GPL-2.0-or-later
"""Project PAVGSUB's TCG helper call and its unsigned widened subtraction."""

from pathlib import Path
import re

from Functions.source import check_definition
from Integer.check import cases, compact, function, require, stripped, switches


FORMS = ("PAVGSUB1", "PAVGSUB2")


def generate(root: Path, emitter: str) -> str:
    def read(path):
        return stripped((root / path).read_text(encoding="utf-8"))

    sources = read("target/ia64/arch/simd-ops.c")
    check_definition(sources, "simd_lane", "uint64_t", "uint64_t value, int index, int bits",
                     "return (value >> (index * bits)) & (((uint64_t)1 << bits) - 1);")
    check_definition(sources, "ia64_simd_pavg_value", "uint64_t",
                     "uint32_t op_sel, uint64_t a, uint64_t b", """
        bool sub = op_sel == 2 || op_sel == 3;
        bool raz = op_sel == 4 || op_sel == 5;
        int bits = (op_sel == 0 || op_sel == 2 || op_sel == 4) ? 8 : 16;
        int lanes = 64 / bits;
        uint64_t mask = ((uint64_t)1 << bits) - 1;
        uint64_t ext_mask = ((uint64_t)1 << (bits + 1)) - 1;
        uint64_t result = 0;
        for (int i = 0; i < lanes; i++) {
            uint64_t left = simd_lane(a, i, bits);
            uint64_t right = simd_lane(b, i, bits);
            uint64_t temp;
            uint64_t lane;
            if (sub) {
                temp = (left - right) & ext_mask;
                lane = ((temp >> 1) | (temp & 1)) & mask;
            } else if (raz) {
                lane = ((left + right + 1) >> 1) & mask;
            } else {
                temp = left + right;
                lane = ((temp >> 1) | (temp & 1)) & mask;
            }
            result |= lane << (i * bits);
        }
        return result;
    """)
    check_definition(read("target/ia64/helper/helper-simd.c"), "helper_simd_pavg", "uint64_t",
                     "uint32_t op_sel, uint64_t a, uint64_t b",
                     "return ia64_simd_pavg_value(op_sel, a, b);")
    helpers = read("target/ia64/helper.h")
    require(re.search(r"^DEF_HELPER_FLAGS_3\(simd_pavg, TCG_CALL_NO_RWG_SE, i64, i32, i64, i64\)$",
                      helpers, re.M), "Unexpected SIMD average helper ABI")

    body = function(emitter, "ia64_gen_simd")
    switch, = switches(body)
    dispatch = cases(switch[2])
    require(compact(body[:switch[0]]) == "constIA64SimdOperands*op=&insn->operands.simd;switch(insn->opcode)",
            "Unexpected packed average operand view")
    average_forms = {name for name, branch in dispatch.items()
                     if branch == dispatch.get("PAVGSUB1")}
    require(average_forms == {"PAVG1", "PAVG2", *FORMS},
            "Unexpected packed average opcode group")

    selectors = re.fullmatch(
        r"\{uint32_tsel;TCGv_i64result;"
        r"if\(insn->opcode==IA64_OP_PAVG1\)\{sel=op->immediate\?4:0;\}"
        r"elseif\(insn->opcode==IA64_OP_PAVG2\)\{sel=op->immediate\?5:1;\}"
        r"elseif\(insn->opcode==IA64_OP_PAVGSUB1\)\{sel=(\d+);\}else\{sel=(\d+);\}"
        r"if\(op->destination==0\)\{break;\}result=tcg_temp_new_i64\(\);"
        r"if\(sel==0\|\|sel==1\|\|sel==4\|\|sel==5\)\{"
        r"ia64_gen_packed_average\(result,ia64_gr_src\(op->source1\),ia64_gr_src\(op->source2\),"
        r"\(sel&1\)\?16:8,sel>=4\);\}else\{"
        r"gen_helper_simd_pavg\(result,tcg_constant_i32\(sel\),ia64_gr_src\(op->source1\),"
        r"ia64_gr_src\(op->source2\)\);\}"
        r"tcg_gen_mov_i64\(cpu_gr\[op->destination\],result\);"
        r"ia64_gen_gr_nat_from_2\(insn,op->destination,op->source1,op->source2\);break;\}",
        compact(dispatch["PAVGSUB1"]),
    )
    require(selectors is not None, "Unexpected PAVGSUB TCG dispatch")
    tag1, tag2 = map(int, selectors.groups())
    require({tag1, tag2} <= {2, 3}, "PAVGSUB did not select the helper subtraction path")

    definitions = ["""
inductive AverageSubForm where
  | bytes | halfwords

-- Specialize the pure helper's unsigned 64-bit operations before comparing
-- their output to the SDM's width-plus-one difference.
private def cAverageSubLane (width index : Nat) (a b : BitVec 64) : BitVec 64 :=
  let mask : BitVec 64 := (1 <<< width) - 1
  let extMask : BitVec 64 := (1 <<< (width + 1)) - 1
  let left := (a >>> (index * width)) &&& mask
  let right := (b >>> (index * width)) &&& mask
  let temp := (left - right) &&& extMask
  ((((temp >>> (1 : Nat)) ||| (temp &&& 1)) &&& mask) <<< (index * width))
"""]
    for tag in (2, 3):
        width = 8 if tag == 2 else 16
        lanes = [f"cAverageSubLane {width} {index} a b" for index in range(64 // width)]
        definitions.append(f"private def cPavg{tag} (a b : BitVec 64) : BitVec 64 :=\n"
                           f"  0 ||| {' ||| '.join(lanes)}\n")

    definitions.append(f"""
def tcgAverageSub (form : AverageSubForm) (a b : BitVec 64) : BitVec 64 :=
  match form with
  | .bytes => cPavg{tag1} a b
  | .halfwords => cPavg{tag2} a b
""")
    definitions.append("def sdmAverageSub (form : AverageSubForm) (a b : BitVec 64) : BitVec 64 :=\n"
                       "  match form with")
    for form, width in (("bytes", 8), ("halfwords", 16)):
        lanes = [f"SDM.averageSub (a.extractLsb' {index * width} {width}) "
                 f"(b.extractLsb' {index * width} {width})" for index in reversed(range(64 // width))]
        definitions.append(f"  | .{form} =>\n    " + " ++\n    ".join(f"({lane})" for lane in lanes))
    definitions.append("""
theorem averageSub_matches (form : AverageSubForm) (a b : BitVec 64) :
    tcgAverageSub form a b = sdmAverageSub form a b := by
  cases form <;>
    dsimp only [tcgAverageSub, sdmAverageSub, cPavg2, cPavg3, cAverageSubLane, SDM.averageSub] <;>
    bv_decide
""")
    return "\n".join(definitions)
