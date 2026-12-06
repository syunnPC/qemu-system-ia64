# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the native register model to the reviewed C and TCG source bodies."""

import hashlib
from pathlib import Path

from Decode.check import get_match, uncomment
from Functions.source import CPU, SYSTEM, TCG_HELPERS, compact, function

HERE = Path(__file__).resolve().parent
TRANSLATOR = "target/ia64/translate/translate.c"
TRANSLATE_HEADER = "target/ia64/translate/translate.h"
DECODER = "target/ia64/decode/decode.c"
GEN_SYSTEM = "target/ia64/translate/gen-system.c"
SYSTEM_HELPER = "target/ia64/helper/helper-system.c"
HOST_UTILS = "include/qemu/host-utils.h"
MOVE_CASES = "f56c8d1c47efc920587c5afffc8860e298d0fe77352a99acd19b0c46deccd121"

# These bodies are transcribed in NativeRegisters.lean.inc. Pin the
# whitespace/comment-independent form so a change requires rechecking that
# transcription. The Lean model interprets TCG register operations and the
# semantic contracts of ctz64 and ctpop64.
BODIES = {
    SYSTEM: (
        ("ia64_normalize_rrb_pr_slow", "uint32_t",
         "uint32_t rrb",
         "ac2dc69026bdf4f213f6cd5ebe22f03b5ba3b0af4eb89390cf1427cfacb1d638"),
        ("ia64_normalize_rrb_pr", "uint32_t",
         "uint32_t rrb",
         "b36ebcfce625ea550eaa1f0f2907db7c3c64a75a5217e5ea19278ce013dce78e"),
        ("ia64_rotl_pr", "uint64_t",
         "uint64_t value, uint32_t shift",
         "c4f22ef3cfcf53bf584dd711f7c8f977f21341fda7a23646a7b6a9d7e5789055"),
        ("ia64_rotr_pr", "uint64_t",
         "uint64_t value, uint32_t shift",
         "6cd8a58fdc0a3ed6f1d0314e70fe98f6fb956287644e7d88f9341abf878f57f1"),
        ("ia64_pack_pr_bit", "uint64_t",
         "const uint64_t *pr, uint32_t bit",
         "db18749acfb8c4d8b79be0aed4b26236b3cd5b26d9d1ce43c3fe9820eef59b16"),
        ("ia64_pack_pr8", "uint64_t",
         "const uint64_t *pr",
         "7980e31677a3f770753a1efcec3d2a28cb9710444b03534e89fa5a7e514cef92"),
        ("ia64_unpack_pr_bit", "void",
         "uint64_t *pr, uint64_t value, uint32_t bit",
         "4aed4d1bf7a5c88b7ae946f657c195151b55718e3337578b207eb644f86d43b8"),
        ("ia64_unpack_pr8", "void",
         "uint64_t *pr, uint64_t value",
         "9476b4dd17617f5d788f99d4d271d55f398b9cbfa31a8a1dbc8b2d48764c89e5"),
        ("ia64_system_read_pr", "uint64_t",
         "const CPUIA64State *env",
         "83ac2f35b09b306d1ebb7a1696d11b91ceefd0266dc652fad13d8f384792edfc"),
        ("ia64_set_cfm_rrb_pr_slow", "void",
         "CPUIA64State *env, uint32_t new_rrb, uint32_t old_rrb",
         "036c205bdcb22a4adbc7dc48c79b904fb3ed0c9dcbac7ae40e72f4646dfd84fe"),
        ("ia64_set_cfm_rrb_pr", "void",
         "CPUIA64State *env, uint32_t new_rrb",
         "b927946cde716a4957f2b70485aa18dcd7d0bce0e12812c5110c24b0255ca50c"),
        ("ia64_rotate_cfm_rrb_pr_right", "void",
         "CPUIA64State *env",
         "be30dc8f7bbff91c52dde07a81539dd6ac742195b3783a0633df9123857b7b6c"),
        ("ia64_system_write_pr", "void",
         "CPUIA64State *env, uint64_t value, uint64_t mask",
         "243538942bb816cd26d9c7ee6238e8eacce93ac3c6e501e081f5b56696f8ad69"),
    ),
    TRANSLATOR: (
        ("ia64_gr_src", "TCGv_i64",
         "uint8_t reg",
         "0367b74cf8a2173c363c30ab1647ddfef6968ea4426865f6b0df6dd5258e3b53"),
        ("ia64_gen_gr_write_nat_clear", "void",
         "const Ia64Instruction *insn, uint8_t reg, TCGv_i64 value",
         "e1fb633228019de1d29e1c611352d113951c1975ae76a66ac9691161616aea86"),
        ("ia64_gen_gr_nat_clear", "void",
         "const Ia64Instruction *insn, uint8_t reg",
         "88d9a97e1c3bebefc21a1b185102f57e5f7376b32ee9959f7cb41ec249c7158f"),
        ("ia64_gen_check_nat_register", "void",
         "const Ia64Instruction *insn, uint8_t reg",
         "0a1676f2f32a24323ba5a87fe5e1142e1dab0faf000a4865867720c9968e5af6"),
        ("ia64_gen_check_nat_consumption", "void",
         "const Ia64Instruction *insn, uint8_t reg, uint64_t isr_access, Ia64NatConsumptionKind kind",
         "38757c4729da981b7c099a0fce084307b271fe00ef1ee14c53bb604dbdb49346"),
        ("ia64_nat_known", "IA64KnownNat",
         "const DisasContext *ctx, uint8_t reg",
         "8f49c86bb608b848edb1db827fced9ce54130df7e9f9bb9b63d482ff6d49f908"),
        ("ia64_insn_nat_known", "IA64KnownNat",
         "const Ia64Instruction *insn, uint8_t reg",
         "6092743aaa45bdb579a7379c06aa66dd7bbfaae5fa68844d63b1ff9025cfc530"),
        ("ia64_invalidate_predicate_mask", "void",
         "DisasContext *ctx, uint64_t mask",
         "5d0365b6a4bc43245e0cf65e1ba42ce9b1a910238f1df26dc55b702cf93aae08"),
        ("ia64_insn_predicate_write_mask", "uint64_t",
         "const Ia64Instruction *insn",
         "c7330bb952bd740a0e95c17453cbc418b4253d707922f7a80ae4c9d6d4c79940"),
        ("ia64_update_predicate_known", "void",
         "DisasContext *ctx, const Ia64Instruction *insn",
         "1d1d365ad04c9960a27a294f5925dbf429b5ea6ff9d9e15d509b3d0070fc9493"),
        ("ia64_insn_writes_predicate_pair", "bool",
         "const Ia64Instruction *insn",
         "a559fb2b8d76e13292b9d2673ee72e0d135f64b3f489409c57bf0a650e812c33"),
        ("ia64_predicate_nullifies_insn", "bool",
         "const Ia64Instruction *insn",
         "1daeba7f84778ca59f7d61d05a96ee6d4c5df4ff8df33746e2c46ac49e8b6faa"),
        ("ia64_current_insn_cannot_execute", "bool",
         "const DisasContext *ctx, const Ia64Instruction *insn",
         "61006930746a864aeaa5283e4dc9d318b6685350e980d33d375387fafe06a6b8"),
    ),
    SYSTEM_HELPER: (
        ("helper_read_pr", "uint64_t",
         "CPUIA64State *env",
         "5ae6789bb50d854ace6feb0d1b6e692f497a1be469a658f95a5df9753f697f3f"),
        ("helper_write_pr", "void",
         "CPUIA64State *env, uint64_t value, uint64_t mask",
         "9e79ccae73b51864c608e620157e535bb61df8e79688e7c5c4309bcaedb9b4a8"),
    ),
    DECODER: (
        ("ia64_pr_mask", "uint64_t",
         "uint64_t raw",
         "5ca6a822d0726a57d87ff4c4bd1bfd530d63884521c4baba0cd7c2c13d0fd1bf"),
        ("ia64_bits", "uint64_t",
         "uint64_t value, unsigned low, unsigned width",
         "393e3216fe4c9e493a34ea8dc07716b88c4de6da845e0a31ad14e17453a7cd2b"),
        ("ia64_sign_extend", "int64_t",
         "uint64_t value, unsigned width",
         "d845f033b6a551fc569122880bd7ebf45435d6cc5b831cda8bffe39966b0e226"),
    ),
    HOST_UTILS: (
        ("ctz64", "int",
         "uint64_t val",
         "3f45d1f171977802a75970592c9d2bc8f441d7d2a998a5c4cf6cf95775278b62"),
        ("ctpop64", "int",
         "uint64_t val",
         "0a26de631a4eda832c406bb618170cb831677369e8d67a0baf75888c01dbd3d0"),
    ),
}


def native_registers(root):
    def load(path):
        return uncomment((root / path).read_text(encoding="utf-8"))

    for path, records in BODIES.items():
        source = load(path)
        for name, result, signature, expected in records:
            body = function(source, name, result, signature)
            digest = hashlib.sha256(compact(body).encode()).hexdigest()
            if digest != expected:
                raise ValueError(f"{path}: stale native register transcription for {name}")

    cpu = load(CPU)
    for name, count in (("GR", 128), ("PR", 64), ("BR", 8)):
        get_match(rf"^#define IA64_{name}_COUNT\s+{count}\b", cpu, f"{name} count")
        get_match(rf"uint64_t {name.lower()}\[IA64_{name}_COUNT\];", cpu, f"{name} backing file")
    for pattern in (r"IA64_PR_TRUE = 0,", r"IA64_PR_ROTATING_BASE = 16,", r"uint8_t cfm_rrb_pr;"):
        get_match(pattern, cpu, pattern)

    system = load(SYSTEM)
    get_match(r"IA64_PR_ROTATING_COUNT = IA64_PR_COUNT - IA64_PR_ROTATING_BASE,", system, "PR width")
    get_match(r"^#define IA64_PR_ROTATING_MASK \(\(1ULL << IA64_PR_ROTATING_COUNT\) - 1\)",
              system, "PR rotating mask")

    nat_kind = compact(load(TRANSLATE_HEADER))
    if ("typedefenumIa64NatConsumptionKind{IA64_NAT_ACCESS,IA64_NAT_NON_ACCESS,}Ia64NatConsumptionKind;"
            not in nat_kind):
        raise ValueError("native register NaT request access classification changed")
    translation = compact(load(TRANSLATOR))
    for name in ("gr", "pr", "br"):
        reg = f"cpu_{name}[i]=tcg_global_mem_new_i64(tcg_env,offsetof(CPUIA64State,{name}[i]),{name}_names[i]);"
        loop = f"for(i=0;i<IA64_{name.upper()}_COUNT;++i){{{reg}}}"
        if loop not in translation:
            raise ValueError(f"{name} TCG register binding changed")
    helpers = load(TCG_HELPERS)
    for pattern in (r"^DEF_HELPER_FLAGS_1\(read_pr, TCG_CALL_NO_WG_SE, i64, env\)$",
                    r"^DEF_HELPER_3\(write_pr, void, env, i64, i64\)$",
                    r"^DEF_HELPER_3\(raise_nat_consumption, noreturn, env, i64, i64\)$"):
        get_match(pattern, helpers, pattern)

    cases = get_match(r"case IA64_OP_MOV_BRGR:(.*?)case IA64_OP_MOV_ARGR:",
                      load(GEN_SYSTEM), "native PR/BR move emitters").group(1)
    if hashlib.sha256(compact(cases).encode()).hexdigest() != MOVE_CASES:
        raise ValueError("stale native PR/BR move emitter transcription")
    return (HERE / "NativeRegisters.lean.inc").read_text(encoding="utf-8")
