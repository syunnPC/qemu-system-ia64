# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind scalar semaphore RMW publication and helper dispatch at generic TCG."""

from hashlib import sha256
import re
from pathlib import Path

from Decode.check import get_match
from Integer.check import compact, require
from SlotControl.check import load
from SlotControl.reify import fixed


OPCODES = ("XCHG1", "XCHG2", "XCHG4", "XCHG8", "CMPXCHG1", "CMPXCHG2",
           "CMPXCHG4", "CMPXCHG8", "FETCHADD4", "FETCHADD8", "CMP8XCHG16")


BODIES = {
    "target/ia64/translate/gen-memory.c": {
        "ia64_gen_check_nat_semaphore": "b417a1647dfed50b777fe9c9c1f45cc3c675c48b53a064dfadc3fc8d67f701f0",
    },
    "tcg/tcg-op-ldst.c": {
        "do_nonatomic_op_i64": "37e812b823dccdeeb3486afae542890a4f065834406ac245102ac5a41241f4d6",
        "do_atomic_op_i64": "81ea92ce6a6a4a97e809651e4aa324251c6bcd5d5755dfe8b1d23f1087139743",
        "do_atomic_op_i32": "23111e9e64fbe3454af89cfe245ff34126df07a19691d8f6fb68e5a56a6a1b43",
        "tcg_gen_nonatomic_cmpxchg_i64_int": "30908376d09783cecf180e901dc064dfe7f8be56a4e3c2a76a9e92a9d40d5c28",
        "tcg_gen_atomic_cmpxchg_i64_int": "655544bc4100f63053ff09e5d1323f99d9cf0de5d716ee6b301310e643c3e675",
        "tcg_gen_atomic_cmpxchg_i32_int": "1bef595cef88e0c9704aaee1a5c3ac457218cc3088c10fa27c7aec77a54d5866",
        "tcg_gen_ext_i64": "667bde7449b6fa9f6f1e94a0546de5e2198c7f7c3c21d191427983ba2205d911",
        "tcg_gen_mov2_i64": "3a2293c184509481299d850c29bb691ba623a1f544515b999d9091d88a044f21",
        "maybe_extend_addr64": "80b46ecef4beb0a2202e460b2d0a4c0019866bcef5f3f8f236280f15729c640f",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_extrl_i64_i32": "4a960f914f7cd09d577bdae85973d7f4409bfaf1c4d847d25c2b84523841b520",
        "tcg_gen_extu_i32_i64": "52b2e15ce3661c50af693b6a956c2853fb2ed2b7b66d59fd9cc798f642110503",
        "tcg_gen_ext8u_i64": "53105a2be414ef68ab9a57e5b57d547d3b40211c72d034cd399288ddaf011ca9",
        "tcg_gen_ext16u_i64": "5d4f7a3c35cb0e3e59fc7c1ae8a15ec904b000a05cb5b2959910937235f5323a",
        "tcg_gen_ext32u_i64": "1415476ef4aa5f60f552bc71f3ad6bcff7dccc1e47f37a9ba3bc56885cc53456",
        "tcg_gen_movcond_i64": "d0d5d42e11f6606b65e31c7f927cc2e2cbd339e904faf4b982cfa69ba485e1b4",
    },
    "target/ia64/translate/translate.c": {
        "ia64_gen_check_alignment_access": "48275bf04300033c6d3fed26d99c4060874285d523934753e326c041617f8599",
        "ia64_gen_read_simple_ar": "2bf37dc38f5c1d49a47559bd46b7fdb683eef37b605aebcea3b734c1110a38a4",
        "ia64_gen_atomic_xchg_i64": "618eb0d0a0e91f0bc3066343fc32be2869a39ecaad2957657b3b4ea27449ef03",
        "ia64_gen_atomic_cmpxchg_i64": "228490d6ad16f0f9e700267eef1097a233806d062a5c2d355c6f8cd740977fdc",
        "ia64_gen_atomic_fetch_add_i64": "cd5a9253b0e3eebe57107f0613a0ea72592a2bdfcff253e4866d8c9d3a4971fc",
    },
}
GEN_ATOMIC_HELPER_DIGEST = "4a6c6e8151003320548f9d65e1872f0dba8681e6c713beee7e25f1eede77b4f8"
GEN_ATOMIC_HELPER128_DIGEST = "c8fc20763d0717c4b24cded0d118d57e8fe735bab6b41a6c2829713673176bee"
GEN_ATOMIC_HELPERS_DIGEST = "c0b88d251b3a34a81f24ecc50b234350a8b2e70185097fa4062380783f451570"


def generate(root):
    for path, names in BODIES.items():
        source = load(root, path)
        for name, digest in names.items():
            fixed(source, name, digest)

    ldst = load(root, "tcg/tcg-op-ldst.c")
    runtime = load(root, "accel/tcg/tcg-runtime.h")
    for source, macro, digest in (
        (ldst, "GEN_ATOMIC_HELPER", GEN_ATOMIC_HELPER_DIGEST),
        (ldst, "GEN_ATOMIC_HELPER128", GEN_ATOMIC_HELPER128_DIGEST),
        (runtime, "GEN_ATOMIC_HELPERS", GEN_ATOMIC_HELPERS_DIGEST),
    ):
        text = get_match(rf"^#define {macro}\([^\n]+\n(?:[^\n]*\\\n)*[^\n]+", source, macro)[0]
        require(sha256(compact(text).encode()).hexdigest() == digest, f"Changed {macro} dispatch or ABI")
    get_match(r"^GEN_ATOMIC_HELPER128\(xchg, mov2, 0\)", ldst, "exchange helper and old-value selector")
    get_match(r"^GEN_ATOMIC_HELPER\(fetch_add, add, 0\)", ldst, "fetch-add helper and old-value selector")
    for family in ("xchg", "fetch_add"):
        get_match(rf"^GEN_ATOMIC_HELPERS\({family}\)", runtime, f"{family} helper declarations")

    for suffix, size, endian in (
        ("b", "8", None), ("w_le", "16", "LE"), ("w_be", "16", "BE"),
        ("l_le", "32", "LE"), ("l_be", "32", "BE"), ("q_le", "64", "LE"), ("q_be", "64", "BE"),
    ):
        length = "i64" if size == "64" else "i32"
        endian_index = "" if endian is None else rf" \| MO_{endian}"
        get_match(rf"\[MO_{size}{endian_index}\] = gen_helper_atomic_cmpxchg{suffix},",
                  ldst, f"cmpxchg{suffix} dispatch")
        get_match(rf"DEF_HELPER_FLAGS_5\(atomic_cmpxchg{suffix}, TCG_CALL_NO_WG,\s*"
                  rf"{length}, env, i64, {length}, {length}, i32\)",
                  runtime, f"cmpxchg{suffix} helper payload")
    helper = load(root, "target/ia64/helper.h")
    get_match(r"^DEF_HELPER_5\(cmpxchg, i64, env, i64, i64, i64, i32\)$",
              helper, "MMIO compare helper ABI")
    get_match(r"^DEF_HELPER_FLAGS_1\(alat_write_cancel, TCG_CALL_NO_RWG, void, env\)$",
              helper, "ALAT cancel helper ABI")
    get_match(r"^DEF_HELPER_FLAGS_2\(check_semaphore_access, TCG_CALL_NO_WG, void, env, i64\)$",
              helper, "semaphore access helper ABI")
    cpu = load(root, "target/ia64/cpu.h")
    get_match(r"typedef enum IA64AlignmentClass \{\s*IA64_ALIGNMENT_GENERIC,\s*"
              r"IA64_ALIGNMENT_INTEGER,\s*IA64_ALIGNMENT_FP,\s*IA64_ALIGNMENT_FP_PAIR,\s*"
              r"IA64_ALIGNMENT_FP_FILL_SPILL,\s*IA64_ALIGNMENT_NATURAL_REQUIRED,",
              cpu, "semaphore natural alignment class")
    return Path(__file__).with_name("AtomicPublication.lean.inc").read_text(encoding="utf-8")
