# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the SDM's A7 reversed-source syntax to concrete decoder tags."""

from itertools import product
from pathlib import Path

from FullDecode.sdm_forms import identifiers

RELATIONS = ("LT", "LE", "GT", "GE")
UPDATES = ("AND", "OR", "OR_ANDCM")


def variants(opcodes=None):
    for width, prefix in enumerate(("CMP", "CMP4")):
        tags = [f"{prefix}_{rel}_{update}" for rel, update in product(RELATIONS, UPDATES)]
        if opcodes is None or set(tags) <= opcodes:
            yield width, prefix, tags


def contracts(namespace=""):
    for width, prefix, _ in variants():
        mnemonic = prefix.lower()
        key = f"sdm-form:{mnemonic}:{mnemonic}.crel.ctype:pseudo-op:4"
        yield (key, identifiers(key),
               f"{namespace}SdmZeroCompareAliasContract {width} {namespace}sdmZeroDecoder{prefix}")


def generate(opcodes):
    selected = list(variants(opcodes))
    if not selected:
        return []
    text = [
        Path(__file__).with_name("SdmCompareAlias.lean.inc").read_text(encoding="utf-8"),
        "namespace FullDecodeImplementation\nopen FullDecodeSpec",
    ]
    swapped = {"LT": "GT", "LE": "GE", "GT": "LT", "GE": "LE"}
    reversed_relation = {"LT": "GE", "LE": "GT", "GT": "LE", "GE": "LT"}
    for width, prefix, _ in selected:
        cases = []
        proofs = []
        for rel in RELATIONS:
            cases.append(f"  | .{rel.lower()} => if major = 12 then bundle{prefix}_{rel}_AND\n"
                         f"      else if major = 13 then bundle{prefix}_{rel}_OR else bundle{prefix}_{rel}_OR_ANDCM")
            for completer in range(6):
                relation = swapped[rel]
                if completer >= 3:
                    relation = reversed_relation[relation]
                update = UPDATES[completer % 3]
                proofs.append(f"  · exact {prefix}_{relation}_{update}_complete")
        definition = "\n".join(cases)
        proof = "\n".join(proofs)
        key, name, claim = tuple(contracts())[width]
        text.append(f"""def sdmZeroDecoder{prefix} (major : BitVec 4) (relation : ZeroRelation) : FormDecoder :=
  match relation with
{definition}

theorem sdm_{name} : {claim} := by
  apply sdmZeroAliasesOfBundle
  intro relation update
  cases relation <;> cases update
{proof}
""")
    return [*text, "end FullDecodeImplementation"]
