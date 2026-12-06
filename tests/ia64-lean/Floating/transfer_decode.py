# SPDX-License-Identifier: GPL-2.0-or-later
"""Prove forward GETF/SETF decoding for assigned M19/M18 encodings."""

import argparse
from pathlib import Path
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from FullDecode import check as decode
from SlotControl import check


# Pinned SDM Vol. 3, pp. 3:143 and 3:242, Tables 4-33 and 4-37.
# M19 GETF uses major 4 and M18 SETF uses major 6, both with m=0,
# x=1 and x6 codes 28:SIG, 29:EXP, 30:S, 31:D.
OPCODES = {
    f"{prefix}_{kind}": (major, selector)
    for prefix, major in (("GETF", 4), ("SETF", 6))
    for kind, selector in (("SIG", 28), ("EXP", 29), ("S", 30), ("D", 31))
}


def forward(opcodes=OPCODES):
    lines = ["namespace FullDecodeImplementation", "open FullDecodeSpec"]
    for op in opcodes:
        major, selector = OPCODES[op]
        form = f"(.fpTransfer {major} {selector})"
        lines.append(f"""
private theorem assigned_{op} (unit : UnitCode) (raw : Slot) (address : Word)
    (slot : BitVec 8) (m : formUnit mUnit iUnit bUnit fUnit {form} unit raw)
    (encoding : aEncoding {form} raw) :
    c{op} unit raw address slot = aRecord {form} unit raw address slot := by
  dsimp only [c{op}, p{op}, o{op}, formUnit, aEncoding, aRecord, aRecordTail,
             aR1, aR2, aR3, aPred, aUnc, aPredUpdate, aImm, aCheckFp, aClearP2,
             aStatusField, aFpPrecision, aQualifier, aBranchRegister, reg,
             memAcquire, memRelease, fpLoadAttributes, updateByRegister, updateByImmediate,
             mUnit, iUnit, bUnit, fUnit] at *
  bv_decide

theorem {op}_assigned (low high address : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      {form} low high index) :
    bundle{op} low high address index =
      aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit {form} low high address index :=
  cBundle_onEncoding {form} c{op} cMlx{op} assigned_{op} low high address index encoding
""")
    lines.append("end FullDecodeImplementation")
    return "\n".join(lines)


def generate(root):
    with tempfile.TemporaryDirectory(prefix="ia64-fp-transfer-decode-") as tmp:
        source, _ = decode.generate(root, Path(tmp), tuple(OPCODES))
    return source + "\n" + forward()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    source = generate(args.source_root)
    if args.emit_lean:
        args.emit_lean.write_text(source, encoding="utf-8")
        return
    result = check.lean(source, stack_kib=32768)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    print("Assigned GETF/SETF: eight forward bundle decode contracts")


if __name__ == "__main__":
    main()
