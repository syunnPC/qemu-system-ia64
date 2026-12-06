#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check remaining IA-64 decoder projections against SDM forms."""

from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from FullDecode.check import (HERE, ROOT, Machine, check_adapter, check_model_route, decode,
                   fixup, get_ast, lift_definition, observation_fields, pack,
                   run_lean, selected)

ARGS = "(unit : UnitCode) (raw : Slot) (address : Word) (slot : BitVec 8)"
CALL = "unit raw address slot"
PAIR_ARGS = "(code : BitVec 5) (raw l x : Slot) (address : Word)"
PAIR_CALL = "code raw l x address"
MLX = "(code = 4 ∨ code = 5)"


def field(first, width, word="raw"):
    return f"{word}.extractLsb' {first} {width}"


def selector(*fields):
    return " ∧ ".join(f"{field(first, width)} = {value}" for first, width, value in fields)


def cell(unit, major, *fields):
    return f"unit = {unit}Unit ∧ " + selector((37, 4, major), *fields)


def m_system(x6):
    return cell("m", 1, (33, 3, 0), (27, 6, x6))


def reg(first, width=7):
    return f"(reg raw {first} {width})"


def record(*, r1="0", r2="0", r3="0", imm="0", flags="0", sf="0"):
    return f"record unit raw address slot {r1} {r2} {r3} {sf} {imm} {flags}"


def choose(cases):
    return " ".join(f"if {condition} then {value} else" for condition, value in cases) + " 0"


# Suffixes on C tags distinguish the encoded indexed register operations.
INDEXED = {
    "MOV_DBRGR": 0x11, "MOV_IBRGR": 0x12, "MOV_PKRGR": 0x13,
    "MOV_PMCGR": 0x14, "MOV_PMDGR": 0x15, "MOV_CPUID": 0x17,
    "MOV_GRDBR": 0x01, "MOV_GRIBR": 0x02, "MOV_GRPKR": 0x03,
    "MOV_GRPMC": 0x04, "MOV_GRPMD": 0x05,
}
NO_TAG = ["FMOV", "MPYSH", "MPYUH", "MUX", *INDEXED, "MOV_DAHRGR_INDEXED", "MOV_IP", "SUM"]
ALIASES = {**{name: name + "_INDEXED" for name in INDEXED},
           "MOV_IP": "MOV_CURRENT_IP", "SUM": "SUM_UM"}
BUNDLE_FORMS = ("BREAK", "CHK_A", "CHK_A_CLR", "PROBE_R", "PROBE_W", "PROBE_RW", "LFETCH", "LFETCH_FAULT", "HINT_X")

IMM21 = "(imm21 raw)"
SF = reg(34, 2)


def ordinary_forms():
    # SDM Volume 3 pages 3:320, 3:344, 3:356, and 3:365.
    yield "BREAK", choose([
        (cell("m", 0, (27, 9, 0)), record(imm=IMM21)),
        (cell("i", 0, (27, 9, 0)), record(imm=IMM21)),
        (cell("x", 0, (27, 9, 0)), record(imm=IMM21)),
        (cell("b", 0, (27, 6, 0)), record()),
        (cell("f", 0, (27, 7, 0)), record(imm=IMM21, sf=SF)),
    ])
    # M22/M23 and Table 4-74.
    for clear, opcode in enumerate(("CHK_A", "CHK_A_CLR")):
        yield opcode, choose([
            (cell("m", 0, (33, 3, 4 + 2 * fp + clear)),
             record(r2=reg(6), imm="(checkDisplacement raw)", flags=str(fp << 8)))
            for fp in range(2)
        ])
    # M38–M40.
    for sense, opcode in enumerate(("PROBE_R", "PROBE_W")):
        yield opcode, choose([
            (m_system(0x38 + sense), record(r1=reg(6), r2=reg(13), r3=reg(20))),
            (m_system(0x18 + sense), record(r1=reg(6), r3=reg(20),
                                          imm="(probeImmediate raw)", flags="4")),
            (m_system(0x32 + sense), record(r3=reg(20),
                                          imm="(probeImmediate raw)", flags="12")),
        ])
    yield "PROBE_RW", choose([(m_system(0x31), record(r3=reg(20),
                                                     imm="(probeImmediate raw)", flags="12"))])
    # M42/M43.
    for opcode, ext in INDEXED.items():
        yield opcode + "_INDEXED", choose([
            (m_system(ext), record(r1=reg(6 if ext >= 0x10 else 13), r3=reg(20)))
        ])
    # I25 and M44, also accounting for their legacy tags in NO_TAG.
    yield "MOV_CURRENT_IP", choose([(cell("i", 0, (27, 9, 0x30)), record(r1=reg(6)))])
    yield "SUM_UM", choose([(cell("m", 0, (33, 3, 0), (27, 4, 4)),
                             record(imm="(maskImmediate raw)"))])
    # M13–M15 and M51. M52 uses the former M13 0x2c selector with bit 19 set.
    for fault, opcode in enumerate(("LFETCH", "LFETCH_FAULT")):
        extensions = range(0x2c + 2 * fault, 0x2e + 2 * fault)
        cases = []
        for ext in extensions:
            m51 = ((19, 1, 0),) if ext == 0x2c else ()
            cases += [
                (cell("m", 6, (36, 1, 0), (30, 6, ext), (27, 1, 0), *m51),
                 record(r3=reg(20))),
                (cell("m", 6, (36, 1, 1), (30, 6, ext), (27, 1, 0)),
                 record(r2=reg(13), r3=reg(20), flags=str(1 << 14))),
                (cell("m", 7, (30, 6, ext)),
                 record(r3=reg(20), imm="(prefetchImmediate raw)", flags=str(1 << 13))),
            ]
        yield opcode, choose(cases)


DEFS = """
def record (unit : UnitCode) (raw : Slot) (address : Word) (slot r1 r2 r3 sf : BitVec 8)
    (imm : Word) (flags : BitVec 16) (p1 : BitVec 8 := 0) : Observation :=
  1#1 ++ unit.zeroExtend 32 ++ raw.zeroExtend 64 ++ address ++ slot ++ reg raw 0 6 ++
    r1 ++ r2 ++ r3 ++ p1 ++ 0#24 ++ sf ++ 0#8 ++ imm ++ 0#64 ++ flags ++ 2#2

def imm21 (raw : Slot) : Word :=
  (raw.extractLsb' 36 1 ++ raw.extractLsb' 6 20).zeroExtend 64

def longImmediate (l x : Slot) : Word :=
  (l ++ x.extractLsb' 36 1 ++ x.extractLsb' 6 20).zeroExtend 64

def checkDisplacement (raw : Slot) : Word :=
  (raw.extractLsb' 36 1 ++ raw.extractLsb' 13 20 ++ 0#4).signExtend 64

def probeImmediate (raw : Slot) : Word := (raw.extractLsb' 13 2).zeroExtend 64

def maskImmediate (raw : Slot) : Word :=
  (raw.extractLsb' 36 1 ++ raw.extractLsb' 31 2 ++ raw.extractLsb' 6 21).zeroExtend 64

def prefetchImmediate (raw : Slot) : Word :=
  (raw.extractLsb' 36 1 ++ raw.extractLsb' 27 1 ++ raw.extractLsb' 13 7).signExtend 64
"""
UNFOLD = "record, reg, imm21, longImmediate, checkDisplacement, probeImmediate, maskImmediate, prefetchImmediate"


def project(machine, result, opcode, name, args, call, *, equal_sources=False):
    bits = machine.bits
    predicate = selected(machine, result, opcode)
    if equal_sources:
        operands = result.fields["operands"].fields["decoder"].fields
        predicate = bits.both(predicate, bits.eq(operands["r2"], operands["r3"]))
    image = tuple(bits.restrict(bit, predicate) for bit in pack(observation_fields(machine, result)))
    return [
        lift_definition(bits, f"tag{name}", args, predicate),
        lift_definition(bits, f"operands{name}", args, image, "Observation"),
        f"def {name} {args} : Observation := if tag{name} {call} then operands{name} {call} else 0",
    ]


def matcher(name, spec, args=ARGS, call=CALL, hypothesis="", *, definitions=""):
    return f"""
theorem {name}_matches {args} {hypothesis} :
    {name} {call} = {spec} := by
  dsimp only [{name}, tag{name}, operands{name}, {definitions}{UNFOLD}, mUnit, iUnit, bUnit, fUnit, xUnit]
  <;> bv_decide
"""


def supplemental(machine, ordinary, paired, *, audit=False, only=None):
    bits = machine.bits
    text = ["namespace FullDecodeImplementation", "open FullDecodeSpec",
            "set_option maxRecDepth 16384", "set_option maxHeartbeats 0",
            "set_option linter.unusedVariables false", DEFS,
            (HERE / "RemainingBundle.lean.inc").read_text()]

    for opcode, expected in ordinary_forms():
        if only is not None and opcode not in only:
            continue
        text.extend(project(machine, ordinary, opcode, f"remaining{opcode}", ARGS, CALL))
        text.append(f"def expected{opcode} {ARGS} : Observation := {expected}")
        text.append(matcher(f"remaining{opcode}", f"expected{opcode} {CALL}",
                            definitions=f"expected{opcode}, "))
        if opcode != "BREAK":
            text.extend(project(machine, paired, opcode, f"pair{opcode}", PAIR_ARGS, PAIR_CALL))
            text.append(matcher(f"pair{opcode}", "0", PAIR_ARGS, PAIR_CALL,
                                f"(paired : {MLX})"))
            text.append(f"""
theorem expected{opcode}_noX (raw : Slot) (address : Word) (slot : BitVec 8) :
    expected{opcode} xUnit raw address slot = 0 := by
  dsimp only [expected{opcode}, mUnit, iUnit, bUnit, fUnit, xUnit]
  <;> bv_decide

theorem remaining{opcode}_bundle : RemainingBundleContract remaining{opcode} pair{opcode}
    expected{opcode} := by
  exact remainingBundle_matches _ _ _ remaining{opcode}_matches
    pair{opcode}_matches expected{opcode}_noX
""")

    # X1 and X5. Keep BREAK's observed field limited to its architectural IIM payload.
    for opcode, ext, y, imm in (("BREAK", 0, "", "imm21 x"),
                                ("HINT_X", 1, " ∧ x.getLsbD 26 = true", "longImmediate raw x")):
        if only is not None and opcode not in only:
            continue
        name = f"pair{opcode}"
        text.extend(project(machine, paired, opcode, name, PAIR_ARGS, PAIR_CALL))
        expected = (f"if {MLX} ∧ " + selector((37, 4, 0), (33, 3, 0), (27, 6, ext)).replace("raw", "x")
                    + f"{y} then record xUnit x address 1 0 0 0 0 ({imm}) 0 else 0")
        text.append(matcher(name, f"({expected})", PAIR_ARGS, PAIR_CALL, f"(paired : {MLX})" + (" (x3 : x.extractLsb' 33 3 = 0)" if opcode == "HINT_X" else "")))
        text.append(f"""
theorem {opcode}_skips {PAIR_ARGS}
    (paired : {MLX})
    (assigned : {selector((37, 4, 0), (33, 3, 0), (27, 6, ext)).replace('raw', 'x')}{y}) :
    cPairSkip {PAIR_CALL} = true := by
  dsimp only [cPairSkip]
  bv_decide
""")

    if only is None or "BREAK" in only:
        x_selector = selector((37, 4, 0), (33, 3, 0), (27, 6, 0)).replace("raw", "x")
        text.append(f"""
-- X1 ignores the upper 41 bits for the Break Instruction fault. The SDM
-- assigns the IIM payload to the low 21 bits (Volume 3, page 3:29).
def expectedBreakLong (x : Slot) (address : Word) : Observation :=
  if {x_selector} then record xUnit x address 1 0 0 0 0 (imm21 x) 0 else 0

theorem breakLong_matches {PAIR_ARGS} (mlx : {MLX}) :
    pairBREAK {PAIR_CALL} = expectedBreakLong x address := by
  simpa only [mlx, expectedBreakLong, true_and] using pairBREAK_matches {PAIR_CALL} mlx

theorem breakTail_matches {PAIR_ARGS} (mlx : {MLX}) :
    cPairSkip {PAIR_CALL} = true ∨ expectedBREAK xUnit x address 2 = 0 := by
  by_cases assigned : {x_selector}
  · exact .inl (BREAK_skips {PAIR_CALL} mlx assigned)
  · right
    dsimp only [expectedBREAK, mUnit, iUnit, bUnit, fUnit, xUnit]
    bv_decide

theorem remainingBREAK_bundle :
    BreakBundleContract remainingBREAK pairBREAK expectedBREAK expectedBreakLong :=
  breakBundle_matches _ _ _ _ remainingBREAK_matches breakLong_matches breakTail_matches
""")

    if only is not None:
        return [*text, "end FullDecodeImplementation"]

    for opcode in NO_TAG + ["HINT_X"]:
        for prefix, result, args, call, domain in (
            ("ordinary", ordinary, ARGS, CALL, ""), ("paired", paired, PAIR_ARGS, PAIR_CALL, f"(admitted : {MLX})")
        ):
            if opcode == "HINT_X" and prefix == "paired":
                continue
            name = f"{prefix}{opcode}"
            text.append(lift_definition(bits, name, args, selected(machine, result, opcode)))
            text.append(f"theorem {name}_absent {args} {domain} : {name} {call} = false := by\n"
                        f"  dsimp only [{name}] <;> bv_decide")

    for legacy, canonical in ALIASES.items():
        text.append(f"""
theorem remaining{legacy}_canonical :
    RemainingBundleContract remaining{canonical} pair{canonical} expected{canonical} ∧
    (∀ unit raw address slot, ordinary{legacy} unit raw address slot = false) ∧
    (∀ code l m x address, (code = 4 ∨ code = 5) → paired{legacy} code l m x address = false) :=
  ⟨remaining{canonical}_bundle, ordinary{legacy}_absent, paired{legacy}_absent⟩
""")

    # mov f1=f3 is the source-equality specialization of F9 fmerge.s.
    for name, result, args, call in (
        ("moveFP", ordinary, ARGS, CALL), ("pairMoveFP", paired, PAIR_ARGS, PAIR_CALL)
    ):
        text.extend(project(machine, result, "FMERGE_S", name, args, call,
                            equal_sources=True))
    text.append(f"""
def expectedMoveFP {ARGS} : Observation :=
  if {cell("f", 0, (33, 1, 0), (27, 6, 16))} ∧
      {field(13, 7)} = {field(20, 7)}
  then {record(r1=reg(6), r2=reg(20), r3=reg(20), sf=SF)} 16 else 0
""")
    text.append(matcher("moveFP", f"expectedMoveFP {CALL}", definitions="expectedMoveFP, "))
    text.append(matcher("pairMoveFP", "0", PAIR_ARGS, PAIR_CALL, f"(paired : {MLX})"))
    text.append("""
theorem expectedMoveFP_noX (raw : Slot) (address : Word) (slot : BitVec 8) :
    expectedMoveFP xUnit raw address slot = 0 := by
  dsimp only [expectedMoveFP, fUnit, xUnit]
  bv_decide

theorem remainingFMOV_canonical :
    RemainingBundleContract moveFP pairMoveFP expectedMoveFP ∧
    (∀ unit raw address slot, ordinaryFMOV unit raw address slot = false) ∧
    (∀ code l m x address, (code = 4 ∨ code = 5) → pairedFMOV code l m x address = false) :=
  ⟨remainingBundle_matches _ _ _ moveFP_matches pairMoveFP_matches expectedMoveFP_noX,
    ordinaryFMOV_absent, pairedFMOV_absent⟩
""")
    text.extend(project(machine, ordinary, "ILLEGAL", "remainingILLEGAL", ARGS, CALL))
    text.append(EXTRAS)
    if audit:
        for opcode in ("NOP", "HINT_F", "MOV_MSRGR", "MOV_GRMSR"):
            text.extend(project(machine, ordinary, opcode, f"audit{opcode}", ARGS, CALL))
    text.extend(["end FullDecodeImplementation", (HERE / "I14.lean.inc").read_text()])
    return text


EXTRAS = """
-- An independently specified purple region. ILLEGAL also represents
-- other encoding classes, which are not characterized by this claim.
theorem illegalMemoryPurple (raw : Slot) (address : Word) (slot : BitVec 8)
    (purple : raw.extractLsb' 37 4 = 2 ∨ raw.extractLsb' 37 4 = 3) :
    tagremainingILLEGAL mUnit raw address slot = true ∧
      (remainingILLEGAL mUnit raw address slot).extractLsb' 50 32 = 3 := by
  dsimp only [remainingILLEGAL, tagremainingILLEGAL, operandsremainingILLEGAL, mUnit]
  bv_decide

"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--audit", type=Path, help="append local counterexample checks")
    options = parser.parse_args()
    with TemporaryDirectory(prefix="ia64-remaining-decode-") as tmp:
        work = Path(tmp)
        from FullDecode.check import STRUCTURAL, layouts

        root = options.source_root.resolve()
        check_model_route(root, (), False)
        machine = Machine(get_ast(root, work))
        ordinary = decode(machine)
        projections, paired, skip = fixup(machine, ordinary)
        check_adapter(root, work, machine, ordinary, paired, skip, ())
        text = [(HERE / "Spec.lean").read_text(), (HERE / "Compare.lean.inc").read_text(),
                "namespace FullDecodeImplementation", "open FullDecodeSpec",
                "set_option linter.unusedVariables false"]
        for unit in ("M", "I", "B", "F", "L", "X", "RESERVED"):
            text.append(f"def {unit.lower()}Unit : UnitCode := {machine.enums[f'IA64_UNIT_{unit}']}")
        text += [*layouts(machine), *projections, STRUCTURAL, (HERE / "Bundle.lean.inc").read_text(),
                 "end FullDecodeImplementation", *supplemental(machine, ordinary, paired,
                                                               audit=options.audit is not None)]
        if options.audit:
            text.append(options.audit.read_text())
        text = "\n\n".join(text) + "\n"
        if options.emit_lean:
            options.emit_lean.write_text(text)
        proof = work / "Remaining.lean"
        proof.write_text(text)
        run_lean(work, proof, "-s", "32768", "-DwarningAsError=true")


if __name__ == "__main__":
    main()
