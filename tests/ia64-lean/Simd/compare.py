# SPDX-License-Identifier: GPL-2.0-or-later
"""Project scalar/helper and vector TCG paths for packed comparisons and extrema."""

from hashlib import sha256
from pathlib import Path

from Functions.simd import simd_model
from Integer.check import cases, compact, require, switches
from SlotControl import check
from SlotControl.reify import fixed, function


EMITTER = "target/ia64/translate/gen-simd.c"
GENERIC = "tcg/tcg-op-vec.c"
DIGESTS = {
    EMITTER: {
        "ia64_simd_vece": "56b174da8e7441ae11c6353f561a778c2a13f07f4028496ebe83e0e2702ffb9a",
        "ia64_simd_vec_temps": "67cb272e3cfceaa3d2c2c0007fc1b2a242b310140aa9ac6150d0d2fbf6f9a6ba",
        "ia64_gen_vec_result_i64": "a45d7b32cb38cecfad9c31e21d00d1ac1f13a99b6f9404ab9be59a077689f63d",
        "ia64_gen_packed_vec_binary": "b768b5b5205792c21b386cf575b7571c6d120c941da467fd26a0aa779d8329db",
    },
    GENERIC: {
        "tcg_gen_dup_i64_vec": "ec845e48a1e4c9950c1c6246c5600d36f9754ebadeec3a14ac551063980d4703",
        "tcg_gen_st_vec": "0b5ade31a89d8ecfb4f9a67ea2636d68568461d2de7e056eded83fc4def0ed6a",
        "tcg_gen_mov_vec_i64": "d3dddffd7133523ebb1bb8df86f11c52e05fb6e2f244bf69008473ac4b55a735",
    },
    "tcg/tcg.c": {"tcg_op_supported": "cb512086fc3b5fe8c8a56518380f76b104d870ff273e0e56e9c9e6fba062f3e5"},
    "tcg/tcg-op.c": {"tcg_gen_ld_i64": "3e0c83aeaeed86d0fdd8e59159495a8e4792975e0d2e9a47d2576ff8f4fab5d1"},
}

# Opcode, element width, and selector from the pinned ia64_gen_simd cases.
COMPARE = tuple((f"pcmp{width // 8}_{suffix}", width, selector * 2 + greater)
                for selector, width in enumerate((8, 16, 32))
                for greater, suffix in enumerate(("eq", "gt")))
EXTREMA = (("pmax1_u", 8, 0), ("pmin1_u", 8, 1), ("pmax2", 16, 2), ("pmin2", 16, 3))


def verify_source(root):
    for path, functions in DIGESTS.items():
        source = check.load(root, path)
        for name, digest in functions.items():
            fixed(source, name, digest)
    switch, = switches(function(check.load(root, EMITTER), "ia64_gen_simd"))
    routes = cases(switch[2])
    for family, digest in (
        (COMPARE, "69dd5d5b5b52252d160677bf0aa1ee7614a2c5f898139cdf0ebad4086c9e192a"),
        (EXTREMA, "fb3105c74ea88f98d863d2de4620cabb89e1a9b1283cc39480b52985dc7d2137"),
    ):
        for opcode, _, _ in family:
            route = compact(routes[opcode.upper()])
            require(sha256(route.encode()).hexdigest() == digest, f"Changed {opcode} TCG route")


def generate(root):
    verify_source(root)
    here = Path(__file__).resolve().parent
    functions = here.parent / "Functions"
    aliases = (functions / "Spec.lean.inc").read_text(encoding="utf-8").split("-- SDM", 1)[0].splitlines()
    aliases = "\n".join(line for line in aliases if not line.startswith("import "))
    specifications = (functions / "SimdSpec.lean.inc").read_text(encoding="utf-8")
    proofs = (functions / "SimdProofs.lean.inc").read_text(encoding="utf-8")
    sad = proofs[proofs.index("private theorem distance_matches"):
                 proofs.index("private theorem first_matches")]
    proofs = sad + proofs[proofs.index("private theorem compare8_matches"):]
    out = [aliases, "end FunctionSpec", specifications,
           "namespace FunctionImplementation\nopen FunctionSpec",
           simd_model(root), proofs, "end FunctionImplementation",
           (here / "Compare.lean.inc").read_text(encoding="utf-8"), "namespace IA64Simd"]
    forms = COMPARE + EXTREMA
    out += ["inductive CompareForm where"] + [f"  | {name}" for name, _, _ in forms]
    vector_proofs = []
    for name, width, tag in forms:
        is_compare = (name, width, tag) in COMPARE
        operation = ("sgt" if tag % 2 else "eq") if is_compare else (
            ("s" if width == 16 else "u") + ("min" if tag % 2 else "max"))
        spec = "comparePacked" if is_compare else "extremumPacked"
        expression = " ++ ".join(
            f"(vectorLane .{operation} (a.extractLsb' {lane * width} {width})"
            f" (b.extractLsb' {lane * width} {width}))"
            for lane in reversed(range(64 // width)))
        out += [f"def vector_{name} (a b : BitVec 64) : BitVec 64 :=\n  {expression}",
                f"private theorem vector_{name}_matches (a b : BitVec 64) :",
                f"    vector_{name} a b = FunctionSpec.{spec} {tag} a b := by",
                f"  simp only [vector_{name}, vectorLane, FunctionSpec.{spec},",
                "    FunctionSpec.compareLane, FunctionSpec.byteExtremum, FunctionSpec.halfwordExtremum,",
                "    FunctionSpec.bytesPacked, FunctionSpec.halfwordsPacked, FunctionSpec.wordsPacked]",
                "  bv_decide"]
        vector_proofs.append(f"vector_{name}_matches")
        if is_compare and tag % 2 == 0:
            out += [f"private theorem scalar_{name}_matches (a b : BitVec 64) :",
                    f"    tcg_equal_{width} a b 0 = FunctionSpec.comparePacked {tag} a b := by",
                    f"  rw [equal_{width}]",
                    f"  simp only [sdm_equal_{width}, SDM.equal, FunctionSpec.comparePacked,",
                    "    FunctionSpec.compareLane, FunctionSpec.bytesPacked,",
                    "    FunctionSpec.halfwordsPacked, FunctionSpec.wordsPacked]",
                    "  bv_decide"]
    out += ["def compareSdmValue (form : CompareForm) (a b : BitVec 64) : BitVec 64 :=",
            "  match form with"]
    for name, _, tag in forms:
        spec = "comparePacked" if name.startswith("pcmp") else "extremumPacked"
        out += [f"  | .{name} => FunctionSpec.{spec} {tag} a b"]
    out += ["def compareTcgValue (form : CompareForm) (dup operation move : Bool)",
            "    (a b : BitVec 64) : BitVec 64 :=", "  match form with"]
    for name, width, tag in forms:
        is_compare = name.startswith("pcmp")
        fallback = (f"tcg_equal_{width} a b 0" if not tag % 2 else
                    f"FunctionImplementation.cHelper_simd_pcmp {tag} a b") if is_compare else (
                    f"FunctionImplementation.cHelper_simd_pminmax {tag} a b")
        out += [f"  | .{name} => compareLowering"
                f" dup operation move ({fallback}) (vector_{name} a b)"]
    scalar_proofs = [f"scalar_{name}_matches" for name, _, tag in COMPARE if not tag % 2]
    out += ["""
theorem packedCompare_matches (form : CompareForm) (dup operation move : Bool)
    (a b : BitVec 64) : compareTcgValue form dup operation move a b = compareSdmValue form a b := by
  cases form <;> simp only [compareTcgValue, compareSdmValue]
  all_goals apply compareLowering_matches
  all_goals simp only [FunctionImplementation.cHelper_simd_pcmp, FunctionImplementation.cHelper_simd_pminmax,
    FunctionImplementation.pcmp_matches, FunctionImplementation.pminmax_matches,
    """ + ", ".join(vector_proofs + scalar_proofs) + "]", "end IA64Simd"]
    return "\n".join(out)
