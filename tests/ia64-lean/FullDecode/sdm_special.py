# SPDX-License-Identifier: GPL-2.0-or-later
"""SDM BREAK and NOP layouts with short and paired template placements."""

from dataclasses import dataclass

from FullDecode.sdm_forms import identifiers, r


@dataclass(frozen=True)
class Format:
    key: str
    single: str
    paired: str
    units: tuple[str, ...]
    has_pair: bool
    nop: bool


def formats(*, has_nop=True, has_break=True):
    if has_nop:
        # NOP's assigned view excludes white B-unit records. The F16
        # and X5 decoder also accepts encodings outside its assigned row.
        for unit, fmt, idx in (("b", "B9", 3), ("m", "M48", 4)):
            yield Format(f"sdm-form:nop:nop.{unit}:{fmt}:{idx}",
                         "cNOP", "cMlxNOP", (unit,), False, True)
    if has_break:
        for unit, fmt, idx in (("b", "B9", 3), ("i", "I19", 2), ("m", "M37", 4),
                               ("f", "F15", 5), ("x", "X1", 6)):
            # The template table's MLX compatibility note allows I19
            # at the X location. I19 and X1 share the low immediate.
            units = ("i", "x") if unit == "i" else (unit,)
            yield Format(f"sdm-form:break:break.{unit}:{fmt}:{idx}",
                         "remainingBREAK", "pairBREAK", units, unit in ("i", "x"), False)
        yield Format("sdm-form:break:break:pseudo-op:1",
                     "remainingBREAK", "pairBREAK", ("b", "i", "m", "f", "x"), True, False)


def keep(form, namespace=""):
    function = "sdmAssignedNop" if form.nop else "sdmUnitView"
    return "fun decoded => " + " || ".join(
        f"{namespace}{function} {namespace}{unit}Unit decoded" for unit in form.units)


def statement(form, namespace=""):
    name = identifiers(form.key)
    observed = f"{namespace}cBundle {namespace}{form.single} {namespace}{form.paired}"
    return (f"∀ low high address index,\n"
            f"    {namespace}sdmRowView ({observed}) ({keep(form, namespace)}) low high address index =\n"
            f"      {namespace}sdmPairBundle {namespace}sdm_{name}_short {namespace}sdm_{name}_pair "
            "low high address index")


def contracts(namespace=""):
    for form in formats():
        yield form.key, identifiers(form.key), statement(form, namespace)


def short_decode(form):
    if form.nop:
        unit, = form.units
        # B9 selects NOP at major 2/x6=0. M48 has x3=0, x6=1,
        # and y=0. All legal immediate and qualifier values are preserved.
        cond = "raw.extractLsb' 37 4 = 2 ∧ raw.extractLsb' 27 6 = 0" if unit == "b" else (
            "raw.extractLsb' 37 4 = 0 ∧ raw.extractLsb' 33 3 = 0 ∧ "
            "raw.extractLsb' 27 6 = 1 ∧ raw.extractLsb' 26 1 = 0")
        return f"if unit = {unit}Unit ∧ {cond} then {record(imm='(sdmShortImmediate raw).zeroExtend 64')} else 0"
    rules = []
    for unit in form.units:
        # B9 ignores imm21 for CR.IIM. F15's sf storage is decoder ABI
        # metadata and does not participate in the selector or CR.IIM.
        cond = "raw.extractLsb' 37 4 = 0 ∧ raw.extractLsb' 27 6 = 0"
        if unit != "b":
            cond += " ∧ raw.extractLsb' " + ("33 1" if unit == "f" else "33 3") + " = 0"
        imm = "0" if unit == "b" else "(sdmShortImmediate raw).zeroExtend 64"
        metadata = f"0#32 ++ {r(34, 2)} ++ 0#8" if unit == "f" else "0#48"
        rules.append(f"if unit = {unit}Unit ∧ {cond} then {record(imm=imm, metadata=metadata)} else")
    return "\n  ".join([*rules, "0"])


def record(unit="unit", raw="raw", slot="slot", metadata="0#48", imm="0"):
    qp = f"({raw}.extractLsb' 0 6).zeroExtend 8"
    return f"sdmRowRecord {unit} {raw} address {slot} ({qp}) 0 0 0 ({metadata}) ({imm}) 2"


def generate(*, has_nop, has_break):
    selected = list(formats(has_nop=has_nop, has_break=has_break))
    if not selected:
        return []
    text = [
        "namespace FullDecodeImplementation\nopen FullDecodeSpec\n"
        "set_option maxRecDepth 16384\nset_option maxHeartbeats 0\n"
        "set_option linter.unusedVariables false",
    ]
    for form in selected:
        name = "sdm_" + identifiers(form.key)
        shorter = short_decode(form)
        paired = "0"
        if form.has_pair:
            x_record = record(unit="xUnit", raw="x", slot="1", imm="(sdmShortImmediate x).zeroExtend 64")
            paired = ("if x.extractLsb' 37 4 = 0 ∧ x.extractLsb' 33 3 = 0 ∧ x.extractLsb' 27 6 = 0 "
                      f"then {x_record} else 0")
        short_defs = ("cNOP, pNOP, oNOP" if form.nop else
                      "remainingBREAK, tagremainingBREAK, operandsremainingBREAK")
        pair_defs = ("cMlxNOP" if form.nop else "pairBREAK, tagpairBREAK, operandspairBREAK")
        record_defs = "sdmUnitView, sdmAssignedNop, sdmRowRecord, sdmShortImmediate"
        units = "reservedUnit, mUnit, iUnit, bUnit, fUnit, lUnit, xUnit"
        mask = keep(form)
        text.append(f"""
def {name}_short : InstructionRow := fun unit raw address slot =>
  {shorter}

def {name}_pair (l x : Slot) (address : Word) : Observation :=
  {paired}

theorem {name}_short_matches (unit : UnitCode) (raw : Slot) (address : Word) (slot : BitVec 8) :
    (let decoded := {form.single} unit raw address slot
     if ({mask}) decoded then decoded else 0) = {name}_short unit raw address slot := by
  dsimp only [{name}_short, {record_defs}, {short_defs}, {units}]
  bv_decide

theorem {name}_pair_matches (code : BitVec 5) (l m x : Slot) (address : Word)
    (mlx : code = 4 ∨ code = 5) :
    (let decoded := {form.paired} code l m x address
     if ({mask}) decoded then decoded else 0) = {name}_pair l x address := by
  dsimp only [{name}_pair, {record_defs}, {pair_defs}, {units}]
  bv_decide

theorem {name}_solo_absent (code : BitVec 5) (l m x : Slot) (address : Word)
    (mlx : code = 4 ∨ code = 5) (notSkipped : cPairSkip code l m x address = false) :
    (let decoded := {form.single} xUnit x address 2
     if ({mask}) decoded then decoded else 0) = 0 := by
  dsimp only [cPairSkip] at notSkipped
  dsimp only [{record_defs}, {short_defs}, {units}]
  bv_decide

theorem {name} : {statement(form)} :=
  sdmRowOfLayout {form.single} {form.paired} ({mask}) {name}_short {name}_pair
    {name}_short_matches {name}_pair_matches {name}_solo_absent
""")
    return [*text, "end FullDecodeImplementation"]
