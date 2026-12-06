# SPDX-License-Identifier: GPL-2.0-or-later
"""Create the full decoder lane's source bindings and contract statements."""

from hashlib import sha256
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from FullDecode.check import FORMS, HERE, REFUTED_FORMS, ROOT
from FullDecode.forms import (ATOMICS16, COMPARE_ALIASES, INTEGER_BITFIELD_ALIASES, INTEGER_FEATURES,
                   INTEGER_TEST_UPDATE_ALIASES)
from FullDecode.long import LONG_FORMS, LONG_REFUTATIONS
from FullDecode.remaining import ALIASES, BUNDLE_FORMS
from sdm import read_catalog
from FullDecode.sdm_alias import contracts as sdm_alias_contracts
from FullDecode.sdm_forms import contracts as sdm_form_contracts, groups as sdm_form_groups
from FullDecode.sdm_special import contracts as sdm_special_contracts

DECODER_SOURCES = (
    "target/ia64/decode/opcode.inc",
    "target/ia64/decode/opcode.h",
    "target/ia64/decode/operand.h",
    "target/ia64/decode/decode.h",
    "target/ia64/decode/decode.c",
    "target/ia64/decoder.h",
    "target/ia64/decoder.c",
    "target/ia64/translate/translate.c",
)
MODEL_SOURCES = ("target/ia64/cpu.h", "target/ia64/arch/system.c")
LONG_SOURCES = DECODER_SOURCES + MODEL_SOURCES + (
    "target/ia64/cpu.c", "target/ia64/translate/gen-branch.c",
)
DAHR_SOURCES = DECODER_SOURCES + ("target/ia64/translate/gen-system.c",)
DAHR_BUNDLE_SOURCES = DAHR_SOURCES + (
    "target/ia64/cpu.c", "target/ia64/cpu.h", "target/ia64/helper.h",
    "target/ia64/translate/gen-integer.c",
)
DAHR_COMPLETION_SOURCES = DAHR_BUNDLE_SOURCES + (
    "target/ia64/arch/exception.c",
    "target/ia64/arch/mmu.c", "target/ia64/arch/system.c",
    "target/ia64/helper/helper-exception.c", "target/ia64/helper/helper-mmu.c",
    "target/ia64/helper/helper-system.c",
)
SOURCES = tuple(dict.fromkeys((
    "target/ia64/cpu.c", "target/ia64/translate/gen-branch.c", *DECODER_SOURCES,
    *MODEL_SOURCES, *DAHR_COMPLETION_SOURCES,
)))


def write_manifest(path, rows):
    existing = path.read_text(encoding="utf-8") if path.is_file() else ""
    ordered = {line: None for line in existing.splitlines() if line.startswith("[")}
    sections = dict((row.splitlines()[0], row) for row in rows[1:])
    order = list(dict.fromkeys((*ordered, *sections)))
    updated = "\n".join([rows[0], *(sections[key] for key in order if key in sections)])
    if updated != existing:
        path.write_text(updated, encoding="utf-8")


def main():
    units = " ".join(f"FullDecodeImplementation.{unit}Unit"
                     for unit in ("reserved", "m", "i", "b", "f", "l", "x"))
    prefix = "# SPDX-License-Identifier: GPL-2.0-or-later\n"
    contracts, proofs = [prefix], [prefix]
    source_hashes = "\n".join(
        f'"{source}" = "{sha256((ROOT / source).read_bytes()).hexdigest()}"'
        for source in SOURCES
    )
    proofs.append("[source]\n" + source_hashes + "\n")
    for opcode, form in (FORMS | REFUTED_FORMS).items():
        negation = "¬ " if opcode in REFUTED_FORMS else ""
        kind = "AoBundleContract" if opcode in ATOMICS16 else "BundleContract"
        args = f"({form}) FullDecodeImplementation.bundle{opcode}"
        if opcode in ATOMICS16:
            args += f" FullDecodeImplementation.aoFault{opcode}"
        if opcode in INTEGER_FEATURES:
            kind = "IntegerFeatureBundleContract"
            args = (f"({form}) .{INTEGER_FEATURES[opcode].lower()} "
                    f"FullDecodeImplementation.bundle{opcode} FullDecodeImplementation.integerFeatureFault{opcode}")
        contracts.append(f'''[contract."decode:{opcode}"]
check = "full-decode"
module = "FullDecode.Implementation"
statement = """
{negation}FullDecodeSpec.{kind} {units}
  {args}
"""\n''')
        table = "counterexample" if opcode in REFUTED_FORMS else "proof"
        with_feature = opcode in ATOMICS16 or opcode in INTEGER_FEATURES
        theorem = "refuted" if opcode in REFUTED_FORMS else "withFeature" if with_feature else "complete"
        paths = DECODER_SOURCES + MODEL_SOURCES if with_feature else DECODER_SOURCES
        bindings = ", ".join(f'"{source}"' for source in paths)
        proofs.append(f"""[{table}."decode:{opcode}"]
theorem = "FullDecodeImplementation.{opcode}_{theorem}"
sources = [ {bindings} ]
""")
    bindings = ", ".join(f'"{source}"' for source in DECODER_SOURCES)
    for alias, (rel, width, reg, imm) in COMPARE_ALIASES.items():
        contracts.append(f'''[contract."decode:{alias}"]
check = "full-decode"
module = "FullDecode.Implementation"
statement = """
FullDecodeSpec.CompareAliasContract {units}
  .{rel} {width} FullDecodeImplementation.bundle{reg} FullDecodeImplementation.bundle{imm}
  FullDecodeImplementation.cCompareAliasTag
"""
''')
        proofs.append(f"""[proof."decode:{alias}"]
theorem = "FullDecodeImplementation.{alias}_canonical"
sources = [ {bindings} ]
""")
    for opcode, form in LONG_FORMS.items():
        args = f"FullDecodeImplementation.lUnit FullDecodeImplementation.xUnit {form}\n  " \
               f"FullDecodeImplementation.bundle{opcode}"
        if opcode in LONG_REFUTATIONS:
            statement = f"¬ FullDecodeSpec.LongBundleContract {args}"
            table, theorem, paths = "counterexample", "refuted", DECODER_SOURCES
        else:
            args += (f" FullDecodeImplementation.cLongCompletion FullDecodeImplementation.cLongStop\n  "
                     f"FullDecodeImplementation.lbRequest{opcode} "
                     "FullDecodeImplementation.cLongBranchTarget FullDecodeImplementation.cLongBranchHints")
            statement = f"FullDecodeSpec.LongBranchContract {args}"
            table, theorem, paths = "proof", "withFeature", LONG_SOURCES
        contracts.append(f'''[contract."decode:{opcode}"]
check = "full-decode"
module = "FullDecode.Implementation"
statement = """
{statement}
"""
''')
        bindings = ", ".join(f'"{source}"' for source in paths)
        proofs.append(f"""[{table}."decode:{opcode}"]
theorem = "FullDecodeImplementation.{opcode}_{theorem}"
sources = [ {bindings} ]
""")
    bindings = ", ".join(f'"{source}"' for source in DECODER_SOURCES)
    for aliases, kind in ((INTEGER_BITFIELD_ALIASES, "ShiftAlias"),
                          (INTEGER_TEST_UPDATE_ALIASES, "PredicateUpdateAlias")):
        for alias, (variant, physical) in aliases.items():
            contracts.append(f'''[contract."decode:{alias}"]
check = "full-decode"
module = "FullDecode.Implementation"
statement = """
FullDecodeSpec.{kind}Contract (FullDecodeSpec.templateUnit {units})
  FullDecodeImplementation.iUnit .{variant} FullDecodeImplementation.bundle{physical}
  FullDecodeImplementation.cBitfieldAliasTag
"""
''')
            proofs.append(f"""[proof."decode:{alias}"]
theorem = "FullDecodeImplementation.{alias}_canonical"
sources = [ {bindings} ]
""")
    for opcode in (*BUNDLE_FORMS, *ALIASES, "BREAK", "FMOV"):
        canonical = ALIASES.get(opcode, opcode)
        ns = "FullDecodeImplementation"
        statement = (f"{ns}.RemainingBundleContract {ns}.remaining{canonical} "
                     f"{ns}.pair{canonical} {ns}.expected{canonical}")
        theorem = f"remaining{opcode}_bundle"
        if opcode in ALIASES:
            statement += (
                f" ∧\n  (∀ unit raw address slot, {ns}.ordinary{opcode} unit raw address slot = false) ∧\n"
                f"  (∀ code l m x address, (code = 4 ∨ code = 5) → "
                f"{ns}.paired{opcode} code l m x address = false)"
            )
            theorem = f"remaining{opcode}_canonical"
        if opcode == "BREAK":
            statement = (f"{ns}.BreakBundleContract {ns}.remainingBREAK {ns}.pairBREAK "
                         f"{ns}.expectedBREAK {ns}.expectedBreakLong")
        if opcode == "FMOV":
            statement = (
                f"{ns}.RemainingBundleContract {ns}.moveFP {ns}.pairMoveFP {ns}.expectedMoveFP ∧\n"
                f"  (∀ unit raw address slot, {ns}.ordinaryFMOV unit raw address slot = false) ∧\n"
                f"  (∀ code l m x address, (code = 4 ∨ code = 5) → "
                f"{ns}.pairedFMOV code l m x address = false)"
            )
            theorem = "remainingFMOV_canonical"
        contracts.append(f'''[contract."decode:{opcode}"]
check = "full-decode"
module = "FullDecode.Implementation"
statement = """
{statement}
"""
''')
        proofs.append(f'''[proof."decode:{opcode}"]
theorem = "{ns}.{theorem}"
sources = [ {bindings} ]
''')
    sdm_rows = sdm_form_groups()
    namespace = "FullDecodeImplementation."
    ordinary = [(key, name, statement, DECODER_SOURCES +
                 (MODEL_SOURCES if any(row.feature_bit is not None for row in sdm_rows[key]) else ()))
                for key, name, statement in sdm_form_contracts(namespace)]
    special = [(key, name, statement, DECODER_SOURCES)
               for key, name, statement in (*sdm_alias_contracts(namespace), *sdm_special_contracts(namespace))]
    long = [
        (f"sdm-form:brl:brl.btype.bwh.ph.dh:{format}:{index}",
         f"brl_brl_btype_bwh_ph_dh_{format}_{index}",
         f"{namespace}SdmLongBranchContract {call} {namespace}bundle{opcode}\n"
         f"  {namespace}cLongCompletion {namespace}cLongStop {namespace}lbRequest{opcode}\n"
         f"  {namespace}cLongBranchTarget {namespace}cLongBranchHints", LONG_SOURCES)
        for index, format, call, opcode in ((1, "X3", "false", "BRL_COND"), (2, "X4", "true", "BRL_CALL"))
    ]
    long.append(("sdm-form:brl:brl.ph.dh:pseudo-op:3", "brl_brl_ph_dh_pseudo_op_3",
        f"∀ low high address index, {namespace}sdmRowView {namespace}bundleBRL_COND "
        f"{namespace}sdmLongUnconditional low high address index =\n"
        f"  {namespace}sdmLongPseudo low high address index", LONG_SOURCES))
    catalog = read_catalog(HERE.parent / "sdm-index.tsv")
    for key, name, statement, paths in (*ordinary, *special, *long):
        if key not in catalog:
            raise ValueError(f"SDM form does not match the effective inventory: {key}")
        bindings = ", ".join(f'"{source}"' for source in paths)
        contracts.append(f'''[contract."{key}"]
check = "full-decode"
module = "FullDecode.Implementation"
statement = """
{statement}
"""
''')
        proofs.append(f'''[proof."{key}"]
theorem = "FullDecodeImplementation.sdm_{name}"
sources = [ {bindings} ]
''')
    for name, theorem, observed, expected in (
        ("m50", "m50MatchesOldModelNoopPath", "cM50HintNoop", "publishedM50"),
        ("m43", "m43DahrMatchesOldModelConditionalFaultPath", "cM43ConditionalIllegal", "publishedM43Dahr"),
    ):
        key = f"route:tcg-dahr-old-models-{name}"
        contracts.append(f'''[contract."{key}"]
check = "dahr-old-models"
module = "FullDecode.DahrImplementation"
statement = """
∀ (raw : BitVec 41) (address : BitVec 64) (slot : BitVec 8),
    (IA64.Dahr.{observed} raw address slot).getLsbD 0 = IA64.Dahr.{expected} raw
"""
''')
        bindings = ", ".join(f'"{source}"' for source in DAHR_SOURCES)
        proofs.append(f'''[proof."{key}"]
theorem = "IA64.Dahr.{theorem}"
sources = [ {bindings} ]
''')
    key = "sdm-form:mov-dahr:mov:M50:1"
    if key not in catalog:
        raise ValueError(f"SDM form does not match the effective inventory: {key}")
    bindings = ", ".join(f'"{source}"' for source in DAHR_BUNDLE_SOURCES)
    contracts.append(f'''[contract."{key}"]
check = "dahr-old-models"
module = "FullDecode.DahrImplementation"
statement = """
open IA64.Dahr IA64Add in
∀ {{α : Type}} (model : ConcreteCpu) (s : Joined α) (f : IA64Tcg.Facts) (c : Context)
  (low high address : BitVec 64) (index : BitVec 2),
  (∀ packet, sdmM50Packet low high address index = some packet →
    IA64Tcg.Sound s.data packet.slot f ∧ EntryFacts s packet.slot {{c with stopAfter := packet.stopAfter}}) →
  cM50Boundary s f c low high address index = sdmM50Boundary model s c low high address index
"""
''')
    proofs.append(f'''[proof."{key}"]
theorem = "IA64.Dahr.m50_form"
sources = [ {bindings} ]
''')
    key = "sdm-form:mov-indirect:mov:M43:1"
    if key not in catalog:
        raise ValueError(f"SDM form does not match the effective inventory: {key}")
    contracts.append(f'''[contract."{key}"]
check = "dahr-old-models"
module = "FullDecode.DahrImplementation"
statement = """
open IA64.Dahr IA64Add in
(∀ (reg : M43Core) (low high address : BitVec 64) (index : BitVec 2),
  cM43Core reg low high address index = sdmM43Core reg low high address index) ∧
(∀ {{α : Type}} (model : ConcreteCpu) (s : Joined α) (f : IA64Tcg.Facts) (c : Context)
    (low high address : BitVec 64) (index : BitVec 2),
  (∀ packet, sdmM43DahrPacket low high address index = some packet →
    IA64Tcg.Sound s.data packet.slot f ∧
      EntryFacts s packet.slot {{c with stopAfter := packet.stopAfter}}) →
  cM43DahrBoundary s f c low high address index = sdmM43DahrBoundary model s c low high address index)
"""
''')
    proofs.append(f'''[proof."{key}"]
theorem = "IA64.Dahr.m43_form"
sources = [ {bindings} ]
''')
    key = "route:tcg-dahr-old-models-m50-completion"
    bindings = ", ".join(f'"{source}"' for source in DAHR_COMPLETION_SOURCES)
    contracts.append(f'''[contract."{key}"]
check = "dahr-old-models"
module = "FullDecode.DahrImplementation"
statement = """
open IA64.Dahr IA64Add in
(∀ {{α : Type}} (_model : ConcreteCpu) (cfg : M50Completion) (s : Joined α)
  (facts : IA64Tcg.Facts) (c : Context) (low high address : BitVec 64) (index : BitVec 2)
  (packet : DahrPacket), sdmM50Packet low high address index = some packet →
    let slot := packet.slot
    let localContext := {{ c with stopAfter := packet.stopAfter }}
    (∃ result, cM50CompleteBundle cfg s facts c low high address index = some result ∧
      result.data = s.data) ∧
    (IA64Tcg.Sound s.data slot facts → EntryFacts s slot localContext →
      IA64ExceptionEntry.SDM.instructionDebugGate slot.ip
        (setEntry s.control (realSlot slot.ri)).psr cfg.breakpoints = false →
      (let noted := m50Noted s.control slot localContext.trackSuppression
       let live := m50Live noted (m50Cleared cfg noted localContext.trackSuppression)
       m50Implemented live localContext = true ∧ live.psr.getLsbD 40 = false) →
      cM50CompleteBundle cfg s facts c low high address index =
        some (m50ReferenceRetirement cfg s slot localContext))) ∧
(∀ {{α : Type}} (_model : ConcreteCpu) (cfg : M50Completion) (s : Joined α)
  (facts : IA64Tcg.Facts) (c : Context) (low high address : BitVec 64) (index : BitVec 2)
  (packet : DahrPacket), sdmM50Packet low high address index = some packet →
    EntryFacts s packet.slot {{c with stopAfter := packet.stopAfter}} →
    packet.slot.ip &&& 15 = 0 → cfg.exceptionConfig.iva &&& 0x7fff = 0 →
    IA64ExceptionEntry.SDM.instructionDebugGate packet.slot.ip
      (setEntry s.control (realSlot packet.slot.ri)).psr cfg.breakpoints = true →
    let slot := realSlot packet.slot.ri
    let before := m50Before cfg (setEntry s.control slot)
    cM50CompleteBundle cfg s facts c low high address index =
      some (.debug s.data (IA64ExceptionEntry.SDM.instructionDebugEntry
        before ⟨packet.slot.ip, slot.number.setWidth 32, 0⟩)))
"""
''')
    proofs.append(f'''[proof."{key}"]
theorem = "IA64.Dahr.m50_data_and_completion"
sources = [ {bindings} ]
''')
    for filename, rows in (("contracts.toml", contracts), ("proofs.toml", proofs)):
        write_manifest(HERE / filename, rows)


if __name__ == "__main__":
    main()
