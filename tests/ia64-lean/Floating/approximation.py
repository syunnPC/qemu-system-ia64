#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the native reciprocal approximation payload against SDM volume 3."""

import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Decode.check import ROOT, get_match, run_lean, uncomment
from ExceptionEntry.check import body, expect, macro
from Floating.check import generate_spill_write
from sdm import MANUALS

SOURCE = "target/ia64/arch/fp.c"
PDF_SHA256 = MANUALS[3][1]
CASES = (("recip", "RECIP_TABLE"), ("recip_sqrt", "RECIP_SQRT_TABLE"))


def entries(text, name):
    match = get_match(rf"\b{name}\[256\]\s*=\s*\{{([\s\da-fA-Fx,]+)\}};", text, name)
    values = [int(word.strip(), 16) for word in match[1].split(",") if word.strip()]
    if len(values) != 256:
        raise ValueError(f"{name} has {len(values)} entries")
    return values


def reference(pdf):
    if hashlib.sha256(pdf.read_bytes()).hexdigest() != PDF_SHA256:
        raise ValueError("expected the pinned Intel SDM volume 3, 323207-001")
    text = subprocess.check_output(["pdftotext", "-layout", str(pdf), "-"], text=True)
    for short, table in CASES:
        values = entries(text, table)
        if any(value >= 1024 for value in values):
            raise ValueError(f"{table} exceeds its ten-bit SDM field")
        yield short, values


def extracted_tables():
    values = {case: [] for case, _ in CASES}
    for line in (HERE / "approximation-tables.tsv").read_text(encoding="utf-8").splitlines():
        if line.startswith("#"):
            continue
        case, start, *fields = line.split("\t")
        if case not in values or int(start) != len(values[case]) or len(fields) != 8:
            raise ValueError(f"invalid approximation table row: {line}")
        values[case].extend(int(entry, 16) for entry in fields)
    if any(len(words) != 256 or not all(0 <= word < 1024 for word in words)
           for words in values.values()):
        raise ValueError("expected two 256-entry ten-bit SDM tables")
    return values


def audit_reference(directories, pin, supplied):
    candidates = [supplied] if supplied else (
        pdf for directory in directories for pdf in sorted(directory.glob("*.pdf")))
    for pdf in candidates:
        if hashlib.sha256(pdf.read_bytes()).hexdigest() == PDF_SHA256:
            if dict(reference(pdf)) != pin:
                raise ValueError("cached approximation tables differ from the pinned PDF")
            print("PASS SDM volume 3 pages 3:129 and 3:132, all 512 approximation entries",
                  flush=True)
            return
    raise ValueError("pinned Intel SDM volume 3, 323207-001, is required")


def observed(source):
    recip_shift, recip_mask = get_match(
        r"return\(mant>>(\d+)\)&(0x[\da-f]+);",
        body(source, "ia64_recip_table_index"), "reciprocal address", full=True).groups()
    parity, parity_shift, sqrt_shift, sqrt_mask = get_match(
        r"return\(\(fmt->exp&(\d+)\)<<(\d+)\)\|\(\(fmt->mant>>(\d+)\)&(0x[\da-f]+)\);",
        body(source, "ia64_recip_sqrt_table_index"), "root address", full=True).groups()
    recip_bias, recip_adjust = get_match(
        r"int32_tresult=\(int32_t\)\((\d+)\*IA64_FP_WRE_BIAS-(\d+)\)-\(int32_t\)exp;"
        r"returnresult>0\?\(uint32_t\)result:0;",
        body(source, "ia64_fp_register_recip_exp"), "reciprocal exponent", full=True).groups()
    sqrt_adjust, sqrt_exp_shift = get_match(
        r"int32_tunbiased=\(int32_t\)exp-IA64_FP_WRE_BIAS;"
        r"int32_tresult=\(IA64_FP_WRE_BIAS-(\d+)\)-\(unbiased>>(\d+)\);"
        r"return\(uint32_t\)result&IA64_FP_WRE_EXP_MASK;",
        body(source, "ia64_fp_register_rsqrt_exp"), "root exponent", full=True).groups()
    recip_write, sqrt_write = (
        get_match(
            rf"uint32_texp=ia64_fp_register_{exponent}_exp\({operand}->exp\);"
            rf"uint64_tmant=\(uint64_t\)ia64_{table}_table\[ia64_{table}_table_index"
            rf"\({operand}{index_field}\)\]<<(\d+);ia64_fr_write_ext\(env,r1,{sign},exp,mant\);",
            body(source, function), "approximation write", full=True)[1]
        for function, exponent, table, operand, index_field, sign in
        (("ia64_frcpa_write_approx", "recip", "recip", "den", "->mant", "den->sign"),
         ("ia64_frsqrta_write_approx", "rsqrt", "recip_sqrt", "val", "", "false"))
    )
    field_mask, sign_shift = get_match(
        r"if\(unlikely\(env->fp.transaction.active\)\)\{ia64_fp_backup_fr\(env,reg\);\}"
        r"ia64_fpreg_from_spill\(env,reg,mant,\(exp&(0x[\da-f]+)\)\|\(\(uint64_t\)sign<<(\d+)\)\);",
        body(source, "ia64_fr_write_ext"), "FR spill payload", full=True).groups()
    bias = macro(source, "IA64_FP_WRE_BIAS")
    exp_mask = macro(source, "IA64_FP_WRE_EXP_MASK")
    normal_prefix = ("ia64_fp_register_format_is_nan(num)||ia64_fp_register_format_is_nan(den)||"
                     "ia64_fp_register_format_is_infinity(num)||ia64_fp_register_format_is_zero(num)||"
                     "ia64_fp_register_format_is_infinity(den)||ia64_fp_register_format_is_zero(den)")
    assist_multiplier, assist_adjust, low, min_margin = get_match(
        re.escape(f"int32_test_exp;if({normal_prefix}){{returnfalse;}}"
                  "est_exp=(int32_t)num->exp-(int32_t)den->exp;") +
        r"returnden->exp==0\|\|den->exp>=(\d+)\*IA64_FP_WRE_BIAS-(\d+)\|\|"
        r"est_exp<=(\d+)-\(int32_t\)IA64_FP_WRE_BIAS\|\|"
        r"est_exp>=\(int32_t\)IA64_FP_WRE_BIAS\|\|num->exp<=(\d+);",
        body(source, "ia64_frcpa_limits_swa_fault"), "finite reciprocal assist limits",
        full=True).groups()
    expect(body(source, "ia64_do_frcpa"),
           "if(ia64_frcpa_limits_swa_fault(&num_fmt,&den_fmt)){"
           "ia64_fpswa_prepare_divide(env,r1,p2,r2,r3,sf);ia64_raise_fp_fault(env,IA64_FP_ISR_SWA);}"
           "ia64_fp_note_unnormal_operand(env,sf,ia64_frcpa_uses_unnormal_operand(&num_raw,&den_raw));"
           "if(!ia64_frcpa_raw_response(env,r1,&num_fmt,&den_fmt,&predicate)){",
           "reciprocal assists precede the approximation", full=False)
    expect(body(source, "ia64_frcpa_raw_response"),
           "else{ia64_frcpa_write_approx(env,r1,den);*predicate=true;}returntrue;",
           "scalar reciprocal approximation and predicate", full=False)
    expect(body(source, "ia64_frsqrta_raw_response"),
           "else{ia64_frsqrta_write_approx(env,r1,val);*predicate=true;}}else{returnfalse;}returntrue;",
           "positive scalar reciprocal-square-root approximation and predicate", full=False)
    return f"""
def cRecipIndex (mantissa : BitVec 64) : BitVec 8 :=
  ((mantissa >>> {recip_shift}) &&& {recip_mask}).setWidth 8

def cSqrtIndex (exponent : BitVec 17) (mantissa : BitVec 64) : BitVec 8 :=
  ((((exponent.setWidth 64) &&& {parity}) <<< {parity_shift}) |||
    ((mantissa >>> {sqrt_shift}) &&& {sqrt_mask})).setWidth 8

def cRecipExp (exponent : BitVec 17) : BitVec 32 :=
  let result := {recip_bias} * {bias} - {recip_adjust} - exponent.setWidth 32
  if (0 : BitVec 32).slt result then result else 0

def cRecipAssist (num den : BitVec 17) : Prop :=
  let estimate := num.setWidth 32 - den.setWidth 32
  den = 0 ∨ {assist_multiplier} * {bias} - {assist_adjust} ≤ den ∨
    estimate.sle ({low} - {bias}) ∨ ({bias} : BitVec 32).sle estimate ∨ num ≤ {min_margin}

def cSqrtExp (exponent : BitVec 17) : BitVec 32 :=
  let unbiased : BitVec 32 := exponent.setWidth 32 - {bias}
  ({bias} - {sqrt_adjust} - unbiased.sshiftRight {sqrt_exp_shift}) &&& {exp_mask}

def cPack (dest : BitVec 7) (sign : Bool) (exp : BitVec 32) (mantissa : BitVec 64) : Write :=
  ⟨dest, mantissa, (exp.setWidth 64 &&& {field_mask}) ||| ((BitVec.ofBool sign).setWidth 64 <<< {sign_shift})⟩

def cRecip (dest : BitVec 7) (sign : Bool) (exp : BitVec 17) (mantissa : BitVec 64) : Write :=
  cPack dest sign (cRecipExp exp) (((cRecipTable (cRecipIndex mantissa)).setWidth 64) <<< {recip_write})

def cSqrt (dest : BitVec 7) (exp : BitVec 17) (mantissa : BitVec 64) : Write :=
  cPack dest false (cSqrtExp exp) (((cSqrtTable (cSqrtIndex exp mantissa)).setWidth 64) <<< {sqrt_write})
"""


def lean_table(name, values):
    lines = [", ".join(f"{word:#05x}" for word in values[start:start + 8])
             for start in range(0, len(values), 8)]
    return (
        f"def {name} (index : BitVec 8) : BitVec 16 :=\n"
        "  (#[" + ",\n     ".join(lines) + "] : Array (BitVec 16))[index.toNat]!\n"
    )


def program(root, pin, source):
    definitions = [generate_spill_write(root), "namespace IA64Approximation",
                   "structure Write where\n  reg : BitVec 7\n  lo : BitVec 64\n  hi : BitVec 64"]
    for (table, _), short in zip(CASES, ("Recip", "Sqrt"), strict=True):
        definitions.append(lean_table(f"c{short}Table", entries(source, f"ia64_{table}_table")))
        definitions.append(lean_table(f"sdm{short}Table", pin[table]))
    return "\n\n".join(definitions + [observed(source),
        (HERE / "Approximation.lean.inc").read_text(encoding="utf-8"),
        (HERE / "ApproximationError.lean.inc").read_text(encoding="utf-8"),
        (HERE / "ApproximationWrite.lean.inc").read_text(encoding="utf-8")])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    parser.add_argument("--sdm-pdf", type=Path)
    parser.add_argument("--sdm-dir", action="append", type=Path, default=[])
    parser.add_argument("--emit-lean", type=Path)
    options = parser.parse_args()
    try:
        pin = extracted_tables()
        if options.sdm_pdf or options.sdm_dir:
            audit_reference(options.sdm_dir, pin, options.sdm_pdf)
        source = uncomment((options.source_root / SOURCE).read_text(encoding="utf-8"))
        result = program(options.source_root, pin, source)
        if options.emit_lean:
            options.emit_lean.write_text(result, encoding="utf-8")
        else:
            with tempfile.TemporaryDirectory(prefix="ia64-fp-approximation-") as tmp:
                work = Path(tmp)
                proof = work / "Check.lean"
                proof.write_text(result, encoding="utf-8")
                run_lean(work, proof, "-DwarningAsError=true")
            print("PASS reciprocal and reciprocal-square-root approximation payloads and strict error bounds")
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"FP approximation check failed: {exc}\n")


if __name__ == "__main__":
    main()
