# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify FR significand direct and fallback TCG publication."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from Floating import frontend
from FullDecode.forms import FP_LOGIC
from Integer import check as c
from SlotControl import check

GROUPS = {
    "logical": ("FAND", "FANDCM", "FOR", "FXOR"),
    "swap": ("FSWAP", "FSWAP_NL", "FSWAP_NR"),
    "mix": ("FMIX_LR", "FMIX_R", "FMIX_L"),
    "extend": ("FSXT_R", "FSXT_L"),
    "parallelMerge": ("FPMERGE", "FPMERGE_S", "FPMERGE_SE"),
    "scalarMerge": ("FMERGE", "FMERGE_S", "FMERGE_SE"),
    "packedCopy": ("FPABS", "FPNEG", "FPNEGABS"),
}
C_EMITTERS = {
    "logical": "ia64_gen_fp_logical",
    "swap": "ia64_gen_fp_swap",
    "mix": "ia64_gen_fp_mix",
    "extend": "ia64_gen_fp_sxt",
      "parallelMerge": "ia64_gen_fp_parallel_merge",
    "scalarMerge": "ia64_gen_fmerge",
    "packedCopy": "ia64_gen_fp_copy",
}
OPCODES = tuple(opcode for group in GROUPS.values() for opcode in group)
HELPERS = ("flogical_and", "flogical_andcm", "flogical_or", "flogical_xor",
           "fswap", "fmix", "fsxt", "fpmerge", "fmerge_ns", "fmerge_s", "fmerge_se", "fpabs", "fpneg", "fpnegabs")


def recipes(root):
    fp = check.load(root, "target/ia64/translate/gen-fp.c")
    cases = c.cases(c.switches(c.function(fp, "ia64_gen_fp"))[0][2])
    result = {}
    names = {name: role for role, name in C_EMITTERS.items()}
    enum = re.search(r"typedef enum IA64FPCopyMode \{([^}]+)\}", fp)
    c.require(enum is not None, "Missing packed sign modes")
    modes = tuple(row.strip() for row in enum[1].split(",") if row.strip())
    c.require(all(mode.isidentifier() for mode in modes), "Unsupported packed sign mode enum")
    codes = {mode: n for n, mode in enumerate(modes)}
    for known, opcodes in GROUPS.items():
        for code, opcode in enumerate(opcodes, start=int(known == "packedCopy")):
            body = c.compact(cases[opcode])
            call = re.fullmatch(r"(ia64_gen_\w+)\(insn,(\w+)\);break;", body)
            c.require(call is not None and call[1] in names, f"Unbound F9 dispatch for {opcode}")
            token = call[2]
            c.require(token.isdecimal() or token in codes, f"Unknown F9 form for {opcode}")
            actual = int(token) if token.isdecimal() else codes[token]
            result[opcode] = ((names[call[1]], actual), (known, code))
    return result


def lean_dispatch(root):
    values = recipes(root)
    lines = ["namespace IA64FpBitwise", "inductive Opcode where", *(f"  | {op}" for op in values)]
    lines += ["inductive Group where", *(f"  | {group}" for group in GROUPS), "  deriving DecidableEq"]
    for column, name in enumerate(("sourceDispatch", "encodingDispatch")):
        lines.append(f"def {name} : Opcode → Group × Nat")
        for opcode, pair in values.items():
            group, code = pair[column]
            lines.append(f"  | .{opcode} => (.{group}, {code})")
    lines += [
        "theorem dispatch_matches (op : Opcode) : sourceDispatch op = encodingDispatch op := by",
        "  cases op <;> rfl",
        "end IA64FpBitwise",
    ]
    return "\n".join(lines)


def validate(root):
    from SlotControl.reify import fixed

    models = {
        "target/ia64/translate/gen-fp.c": {
            "ia64_gen_fp_copy": "aa528a8cd1e99a5364bc88008776a6daf1e8006e44ed11c5c3f3ff4d34766af6",
            "ia64_gen_fp_significand": "06e6a104c82dd1e805d9821b7f380fd44191b6c7202935cd32b91aaeadd53d53",
            "ia64_gen_fp_bitwise_operands": "ebbdd7b8d894036fe24dc0f40c9f883e9ae1d43f8949d3a5c18e6dc1b7227235",
            "ia64_gen_fp_logical": "35fb151a310ecfd2162e305063e3efaf19e236edfe67fb9cb5838fc8b871f865",
            "ia64_gen_fp_swap": "c26861d1d39702bc04b2310c131b7fa3b902a99a8a3e3c2e3e804d563460e1e8",
            "ia64_gen_fp_mix": "70f0ce13c5a0a780f3a90404ecfe822ab26fc8cdb9a1de5773dae5eb100f8314",
            "ia64_gen_fp_sxt": "3b8f6fbb569e0590ba9bfd1766329e8b1bb63c1e790c210f74c0d4347d757927",
            "ia64_gen_fp_parallel_merge": "3e3c7bd1849cfbe84d1a70b3ad1527eb3459af91ecb5cb47b784257a0233266b",
            "ia64_gen_fmerge_helper": "9cbb356b7e32467861d00beac8377d90c10be7e0ce275475ab6e546820da7165",
            "ia64_gen_fmerge_require_binary_normal": "e484431dec40d9838529703c3a9e44505ec1849cedf6df133b7607384a3f435d",
            "ia64_gen_fmerge": "acfd2a2d6854f0ce55a8dbc766c6b7e4ea475d22df2f6de0a26a2305c00718ee",
        },
        "target/ia64/translate/translate.c": {
            "ia64_gen_fr_fmov_slow_read": "da1cde9647cb83f0382b60a2ac36001649e03ddafc5b9be84997756ff233d322",
            "ia64_gen_fr_special_read": "a1e3e1f24d7fa886733f262daadd3e9581e1e27a7f0f42ab9b97d8680d79fbbb",
            "ia64_gen_fr_mov": "8f2ec44e1d3868d508c2485e4153b2da942e864159081be53f1a3f0ad742fa8e",
            "ia64_gen_fr_sig_clear": "8dd00cfbd311a74cb9554348cfb592273b694bb47401acca0bfe39f5959ec238",
            "ia64_gen_fr_sig_read": "20a7d1c250abe15aa355c65d1e724b95587445df15a356a7e3a70521be6b32dd",
            "ia64_fr_significand_src": "96d00b8a97af5e7f6893bd9c576876f62edca51dc8cc90f468741ea6e8ce8a95",
            "ia64_fr_binary_src": "ee751f52a0c43928c2147200237732cbcda6e53c12eead1c3930205d94923be4",
            "ia64_fr_is_writable": "e2e7c0bcedce5a20d2a0ee90e5ee52735492c8b470e6c860d9fcd0eabbfa5268",
            "ia64_gen_fr_mov_sig": "165ecdcbc9f0533895161703437786e86648525df9a9139f2b9f5a59a44abf40",
            "ia64_gen_fr_nat_clear": "a76b7f87c9d8871cf31f67977a561343122ed990e5afec2b7758b4448e0ea4fd",
            "ia64_gen_fr_sig_set": "e242f6092eedb6c7697b4dc49557946d419e0d56805d7276b175d3108d06ebef",
            "ia64_gen_fr_ext_clear": "a1e5313d026043382d92675d7adcd5aaee5cbb297f07ddcd492b05d25df6a140",
            "ia64_gen_fr_mark_written": "82f87ce93ceb75016bbb901c54d0ff6d9785b6f2edcd13cee1fc06352d1aa94c",
        },
        "tcg/tcg-op.c": {
            "tcg_gen_andc_i64": "9ac4c40f11b141d980d3381ddd373e9a65f0033f583e176b942f3dfbfc80d55f",
            "tcg_gen_deposit_i64": "f141d4ab803e301dfe6aa18f5330effb51728855fb0b66bda3e96e249ff7e587",
            "tcg_gen_sextract_i64": "5c25a7d8b4ea11221c82efaeebd0329419f83f6d12e73b9b5d20fd5d4dcf25a4",
            "tcg_gen_sari_i64": "f802e7a9cbd6ada30f0078eba153c3c6814338ccd12a8f1e2336d15962f9a121",
            "tcg_gen_setcondi_i64": "92a8408c2c2d09a9ea886b91739768d8f323c7f612d5ec44cadb10413bac2b75",
            "tcg_gen_setcond_i64": "cfd3a79c8f41b93861ca327974d0c7b9e38c55499fca2581880c58a52dfefe14",
            "tcg_gen_movcond_i64": "d0d5d42e11f6606b65e31c7f927cc2e2cbd339e904faf4b982cfa69ba485e1b4",
            "tcg_gen_st8_i32": "bdc958ff423677680736ca5aa87a83ae262e07bf22cf99388163bb4bed207b30",
        },
    }
    for path, slices in models.items():
        text = check.load(root, path)
        for name, digest in slices.items():
            fixed(text, name, digest)
    source = check.load(root, "target/ia64/translate/translate.c")
    table = check.load(root, "target/ia64/decode/opcode.inc")
    enum = {tag: i for i, tag in enumerate(re.findall(r"IA64_OPCODE\((\w+),", table))}
    target = c.function(source, "ia64_insn_has_invalid_fp_target")
    explicit = c.cases(c.switches(target, "opcode")[0][2])
    target = c.compact(target)
    intervals = re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", target)
    paired = c.cases(c.switches(c.function(source, "ia64_insn_writes_predicate_pair"))[0][2])
    c.require(not set(OPCODES) & paired.keys(), "Significand operation now writes a predicate pair")
    for op in OPCODES:
        reads = (".first",) if op in GROUPS["packedCopy"] else (".first", ".second")
        c.require(frontend.register_access(source, "ia64_insn_fp_read_sets", op) == reads,
                  f"Changed significand read banks for {op}")
        c.require(frontend.register_access(source, "ia64_insn_fp_write_sets", op) == (".destination",),
                  f"Changed significand write bank for {op}")
        c.require(re.search(rf"^IA64_OPCODE\({op}, FP, false, UNKNOWN\)$", table, re.M)
                  and (any(enum[start] <= enum[op] <= enum[end] for start, end in intervals)
                       or op in explicit and c.compact(explicit[op]) ==
                       "returninsn->operands.common.destination<=1;"),
                  f"Changed significand dispatch or destination checks for {op}")
    header = check.load(root, "target/ia64/cpu.h")
    c.require(re.search(r"^#define IA64_FR_ONE\s+0x3ff0000000000000ULL$", header, re.M),
              "Changed fixed binary f1")
    for name, reg in (("ZERO", 0), ("ONE", 1)):
        c.require(re.search(rf"IA64_FR_{name}_INDEX = {reg},", header), f"Changed f{reg} index")
    for name, bit in (("MFL", 4), ("MFH", 5)):
        c.require(re.search(rf"#define IA64_PSR_{name}\s+\(1ULL << {bit}\)", header),
                  f"Changed PSR.{name} position")



def decoder_contracts():
    lines = [
        "namespace IA64FpBitwise", "open FullDecodeSpec FullDecodeImplementation",
        "def encodingForm : Opcode → Form",
        *(f"  | .{op} => {FP_LOGIC[op]}" for op in OPCODES),
        "def decoder : Opcode → Word → Word → Word → BitVec 2 → Observation",
        *(f"  | .{op} => bundle{op}" for op in OPCODES),
        "theorem decoder_matches (op : Opcode) :",
        "    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm op) (decoder op) := by",
        "  cases op",
        *(f"  · exact {op}_complete" for op in OPCODES),
        "end IA64FpBitwise",
    ]
    return "\n".join(lines)


def generate(root, *, extra_decoders=(), extra_helpers=(), include_native=False):
    validate(root)
    frontend.check_admission(root, OPCODES)
    aliases = "\n".join(
        f"def publish_{op} s o f host abi exit site := bundlePublication s o f host abi exit site .{op}"
        for op in OPCODES
    )
    pieces = [
        frontend.generate(root, extra_decoders=(*OPCODES, *extra_decoders),
                          extra_helpers=(*HELPERS, *extra_helpers), significand=True),
        lean_dispatch(root),
        *((HERE / name).read_text() for name in (
            "BitwiseTcgFormats.lean.inc", "BitwiseTcgBody.lean.inc",
            "BitwiseTcgLower.lean.inc", "BitwiseTcgPublication.lean.inc")),
        decoder_contracts(),
        (HERE / "BitwiseTcgSlot.lean.inc").read_text(),
        (HERE / "BitwiseTcgMoveAlias.lean.inc").read_text(),
        "namespace IA64FpBitwise\n" + aliases + "\nend IA64FpBitwise",
    ]
    if include_native:
        from Floating import check as semantics
        from SlotControl.reify import fixed

        value_sources = {
            "target/ia64/arch/fp.c": {
                "ia64_fp_fpack": "5e16b281a046a8963cd9e5bb4b90af8613dcfce447ae84353c9bbe4d86f1eb42",
                "ia64_fp_fpmerge": "33bf70f1604f13d31919a222ae0e55ee570237a612209f996894cd91de04dc3a",
                "ia64_pack_fp32_lanes": "9347f33d6cc4926b2c608d5203c296781b0967af7c279ab76d9b1ff688ed75a2",
                "ia64_fr_packed_significand": "977672bb81e9348ac7807f103bb2dcd2ee1b1611c1de7d8db7775845be11af2b",
                "ia64_fp_fpabs": "1d902a8e7ac5d3295b489e8f609a9a28121029a1476d33284f3d0bfb4bebcc47",
                "ia64_fp_fpneg": "5b49e491929580422e4ae8987df42a85d46881d6b14c9dee879c5f3c76bd4333",
                "ia64_fp_fpnegabs": "e2585f422e535c0331710affbede0e4a202cd1ba3381e38c11a1469074c6fbcf",
            },
            "target/ia64/fpreg.c": {
                "ia64_fpreg_to_binary32": "55ed7f88e4a39f4dbf3de7ef1cbe50a807e7100c0d69d3ee47a5a8733e4c0098",
            },
            "target/ia64/helper/helper-fp.c": {
                "helper_fpack": "bdc4068496d36d5179772f7e4142d2eef2d29131345259ebe3bce1c767078501",
                "helper_fpmerge": "ed83c947d722a24a3d2ebae927089da3d545c66705176bcc3c18be05232838be",
                "helper_fpabs": "747ead2291d3f225c1bf641b5e1a785cae220f2ebdb61347a65049bfdfa25f26",
                "helper_fpneg": "1056d32056856c1c6360787a9b56a8ff25abe5e0d4c15db4bb92f8a59e649a86",
                "helper_fpnegabs": "38cac95c4d95f45123d738dc742a5992172f36d237db8c5869a8461bde871700",
            },
        }
        for path, functions in value_sources.items():
            source = check.load(root, path)
            for name, digest in functions.items():
                fixed(source, name, digest)
        pieces.extend([
            semantics.generate(root, selected_operations="register", include_decoder=False)
            .replace("import Std.Tactic.BVDecide\n", "", 1),
            *((HERE / name).read_text(encoding="utf-8") for name in
              ("NativeLogical.lean.inc", "NativeMerge.lean.inc", "NativePack.lean.inc",
               "NativeParallelMerge.lean.inc")),
        ])
    return "\n\n".join(pieces)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=HERE.parents[2])
    parser.add_argument("--emit-lean", type=Path)
    parser.add_argument("--coverage", action="store_true")
    args = parser.parse_args()
    if args.coverage:
        print(json.dumps({f"tcg:{op}": "FP significand direct and fallback TCG publication"
                          for op in (*OPCODES, "FMOV")}, sort_keys=True))
        return
    program = generate(args.source_root, include_native=True)
    if args.emit_lean:
        args.emit_lean.write_text(program, encoding="utf-8")
        return
    result = check.lean(program, stack_kib=32768)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    print(f"Floating significand frontend: {len(OPCODES) + 1} opcodes refine through generic TCG publication")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
