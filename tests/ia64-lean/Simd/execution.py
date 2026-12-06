# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the SIMD permutation and vector shift-add TCG emitter paths."""

import os
import shlex
import subprocess
from pathlib import Path
import tempfile

from Integer.check import cases, function, require, switches


HERE = Path(__file__).resolve().parent
PERMUTATIONS = tuple(
    f"{family}{size}_{suffix}"
    for size in (1, 2, 4)
    for family, suffixes in (("mix", "lr"), ("unpack", "hl"))
    for suffix in suffixes
)
ZERO_SCANS = ("czx1_l", "czx1_r", "czx2_l", "czx2_r")
OPCODES = PERMUTATIONS + ZERO_SCANS + ("mux1", "mux2", "pshladd2")
SIGNATURES = {
    "ia64_simd_repeated_bit": "uint64_t (unsigned bits, unsigned bit)",
    "ia64_gen_czx": "void (TCGv_i64 result, TCGv_i64 value, unsigned bits, bool from_left)",
    "ia64_simd_vec_temps": "void (DisasContext *ctx)",
    "ia64_gen_vec_result_i64": "void (TCGv_i64 result, TCGv_vec value)",
    "ia64_gen_simd_mix": "void (TCGv_i64 result, TCGv_i64 a, TCGv_i64 b, unsigned bits, bool left)",
    "ia64_gen_unpack": "void (TCGv_i64 result, TCGv_i64 a, TCGv_i64 b, unsigned bits, bool low)",
    "ia64_gen_mux1": "void (TCGv_i64 result, TCGv_i64 value, uint32_t imm)",
    "ia64_gen_mux2": "void (TCGv_i64 result, TCGv_i64 value, uint32_t imm)",
    "ia64_gen_pshladd2_vec": "bool (DisasContext *ctx, TCGv_i64 result, TCGv_i64 a, TCGv_i64 b, unsigned count)",
}


def extract(source):
    emitters = []
    for name, signature in SIGNATURES.items():
        result, params = signature.split(" ", 1)
        emitters.append(f"static {result} {name}{params} {{\n{function(source, name)}\n}}")
    body = function(source, "ia64_gen_simd")
    dispatch, = switches(body)
    implementations = cases(dispatch[2])
    groups = {}
    for name in OPCODES:
        label = f"IA64_OP_{name.upper()}"
        groups.setdefault(implementations[name.upper()], []).append(label)
    enum = "enum { " + ", ".join(f"IA64_OP_{name.upper()}" for name in OPCODES) + " };"
    declarations = []
    for table, entries in (("permutations", PERMUTATIONS), ("zero_scans", ZERO_SCANS)):
        declarations.extend([
            f"static const struct {{ const char *name; unsigned opcode; }} {table}[] = {{",
            *(f'    {{ "{name}", IA64_OP_{name.upper()} }},' for name in entries),
            "};",
        ])
    dispatcher = ["static void emit(DisasContext *ctx, const Ia64Instruction *insn) {",
                  "    const IA64SimdOperands *op = &insn->operands.simd;",
                  "    switch (insn->opcode) {"]
    for implementation, labels in groups.items():
        dispatcher.extend(f"    case {label}:" for label in labels)
        dispatcher.append(implementation)
    dispatcher.extend(["    default: abort();", "    }", "}"])
    return "\n".join([enum, *declarations, *emitters, *dispatcher])


def record(source):
    with tempfile.TemporaryDirectory(prefix="ia64-lean-simd-record-") as tmp:
        root = Path(tmp)
        (root / "emitters.inc").write_text(extract(source))
        exe = root / "record"
        compile_result = subprocess.run(
            [*shlex.split(os.getenv("CC", "cc")), "-std=c11", "-Wall", "-Wextra",
             "-Werror", "-I", str(root), str(HERE / "record.c"), "-o", str(exe)],
            text=True, capture_output=True, check=False)
        require(compile_result.returncode == 0, compile_result.stderr)
        result = subprocess.run([exe], text=True, capture_output=True, check=False)
        require(result.returncode == 0, "SIMD TCG recording failed: " + result.stderr)
    forms = {}
    for line in result.stdout.splitlines():
        opcode, *operands = line.split()
        if opcode == "form":
            name, = operands
            require(name not in forms, f"Duplicate SIMD recording: {name}")
            forms[name] = []
        else:
            forms[name].append((opcode, operands))
    return forms


def sdm_permutations():
    # Intel SDM 2.3, Volume 3, pp. 3:169–172, 3:190–192, 3:270–272.
    for name in PERMUTATIONS:
        family_size, suffix = name.split("_")
        width = int(family_size[-1]) * 8
        if family_size.startswith("mix"):
            lanes = [2 * i + int(suffix == "l") for i in range(32 // width)]
        else:
            offset = 32 // width if suffix == "h" else 0
            lanes = [offset + i for i in range(32 // width)]
        yield name, width, [(s, i) for i in reversed(lanes) for s in ("a", "b")]

    for mode, lanes in {
        0x0: [0, 0, 0, 0, 0, 0, 0, 0],
        0x8: [7, 3, 5, 1, 6, 2, 4, 0],
        0x9: [7, 3, 6, 2, 5, 1, 4, 0],
        0xa: [7, 5, 3, 1, 6, 4, 2, 0],
        0xb: [0, 1, 2, 3, 4, 5, 6, 7],
    }.items():
        yield f"mux1_{mode:x}", 8, [("a", lane) for lane in lanes]
    for mode in range(256):
        lanes = [(mode // (4 ** i)) % 4 for i in (3, 2, 1, 0)]
        yield f"mux2_{mode:02x}", 16, [("a", lane) for lane in lanes]


def lift(operations, vector):
    registers = {"0": "a", "1": "b"}
    bindings = []
    binary = {"and": "&&&", "or": "|||", "shl": "<<<", "shr": ">>>", "mul": "*", "sub": "-"}

    def operand(argument):
        if argument.startswith("#"):
            return f"({int(argument[1:])} : BitVec 64)"
        require(argument in registers, f"Undefined TCG operand: {argument}")
        return registers[argument]

    for op, (destination, *arguments) in operations:
        if vector:
            if op in ("copy", "mov"):
                term, = map(operand, arguments)
            elif op in ("ssadd", "cmp", "bitsel"):
                terms = " ".join(map(operand, arguments))
                model = {"ssadd": "satAdd", "cmp": "cmpMask", "bitsel": "bitSelect"}[op]
                term = f"Pshladd.{model} {terms}"
            elif op == "sari":
                src, count = arguments
                term = f"{operand(src)}.sshiftRight {int(count)}"
            else:
                raise ValueError(f"Unsupported vector TCG operation: {op}")
        elif op in binary:
            lhs, rhs = map(operand, arguments)
            term = f"{lhs} {binary[op]} {rhs}"
        elif op == "mov":
            term, = map(operand, arguments)
        elif op == "not":
            src, = map(operand, arguments)
            term = f"~~~{src}"
        elif op in ("clz", "ctz"):
            src, fallback = map(operand, arguments)
            order = reversed(range(64)) if op == "clz" else range(64)
            tests = [f"if {src}.getLsbD {bit} then {index}"
                     for index, bit in enumerate(order)]
            term = " else ".join([*tests, fallback])
        elif op == "extract":
            src, offset, width = arguments
            term = f"({operand(src)}.extractLsb' {int(offset)} {int(width)}).zeroExtend 64"
        elif op in ("ext8u", "ext16u"):
            src, = map(operand, arguments)
            term = f"({src}.truncate {op[3:-1]}).zeroExtend 64"
        elif op == "bswap64":
            src, = map(operand, arguments)
            term = " ++ ".join(f"({src}.extractLsb' {i * 8} 8)" for i in range(8))
        else:
            raise ValueError(f"Unsupported scalar TCG operation: {op}")
        name = f"v{len(bindings)}"
        bindings.append(f"  let {name} : BitVec {16 if vector else 64} := {term}")
        registers[destination] = name
    require("2" in registers, "SIMD lowering did not write its result")
    return "\n".join([*bindings, f"  {registers['2']}"])


def permutation_proofs(recordings, names):
    proofs = []
    for name, width, elements in sdm_permutations():
        if name not in names:
            continue
        implementation = lift(recordings.pop(name), vector=False)
        spec = " ++ ".join(f"({src}.extractLsb' {i * width} {width})" for src, i in elements)
        proofs.append(f"""def tcg_{name} (a b : BitVec 64) : BitVec 64 :=
{implementation}

def sdm_{name} (a b : BitVec 64) : BitVec 64 := {spec}

theorem {name} (a b : BitVec 64) : tcg_{name} a b = sdm_{name} a b := by
  unfold tcg_{name} sdm_{name}
  bv_decide
""")
    return proofs


def generate(source, *, recorded=None):
    recordings = dict(recorded) if recorded is not None else record(source)
    proofs = [(HERE / "Pshladd.lean.inc").read_text()]
    proofs.extend(permutation_proofs(recordings, PERMUTATIONS + tuple(
        name for name in recordings if name.startswith("mux")
    )))
    # Intel SDM 2.3, Volume 3, pp. 3:49–50.
    for name in ZERO_SCANS:
        implementation = lift(recordings.pop(name), vector=False)
        width = int(name[3]) * 8
        lane_count = 64 // width
        order = reversed(range(lane_count)) if name.endswith("_l") else range(lane_count)
        cases = [f"if b.extractLsb' {width * lane} {width} = 0 then {index}"
                 for index, lane in enumerate(order)]
        spec = " else ".join([*cases, str(lane_count)])
        proofs.append(f"""def tcg_{name} (a b : BitVec 64) : BitVec 64 :=
{implementation}

theorem {name} (a b : BitVec 64) : tcg_{name} a b = ({spec} : BitVec 64) := by
  unfold tcg_{name}
  bv_decide
""")
    for count in (1, 2, 3):
        name = f"pshladd2_{count}"
        implementation = lift(recordings.pop(name), vector=True)
        proofs.append(f"""def tcg_{name} (a b : BitVec 16) : BitVec 16 :=
{implementation}

theorem {name} (a b : BitVec 64) :
    Pshladd.packed tcg_{name} a b = Pshladd.packed (Pshladd.specLane {count}) a b := by
  have projected : tcg_{name} = Pshladd.vectorLane {count} := by
    funext x y
    simp only [tcg_{name}, Pshladd.vectorLane, Nat.repeat, Pshladd.double]
  rw [projected]
  exact Pshladd.vectorPacked (count := {count}) (by decide) (by decide) a b
""")
    require(not recordings, f"Unproved SIMD recordings: {sorted(recordings)}")
    return "\n\n".join(proofs)
