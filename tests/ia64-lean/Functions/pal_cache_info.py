# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the static PAL cache descriptor output expressions."""

from pathlib import Path
import re

from Decode.check import get_match
from SlotControl.reify import recognize

HERE = Path(__file__).resolve().parent


def generate(pal, dispatch, selector):
    get_match(r"^#define PAL_CACHE_INFO\s+0x0002$", pal, "PAL cache descriptor selector")
    if "casePAL_CACHE_INFO:pal_cache_info(env);break;" not in dispatch:
        raise ValueError("Unexpected PAL_CACHE_INFO dispatch")
    descriptor = get_match(r"typedef struct IA64PalCacheInfo \{(.*?)\} IA64PalCacheInfo;",
                           pal, "PAL cache descriptor members")[1]
    members = dict((name, typ) for typ, name in re.findall(r"(\w+)\s+(\w+);", descriptor))
    attributes = re.findall(r"info->attribute=([^;]+);", selector)
    if not attributes or set(attributes) - {"0", "1", "type==1?0:1"}:
        raise ValueError("PAL cache attribute may exceed the two-bit SDM field")

    latencies = re.findall(r"info->store_latency=([^;]+);", selector)
    if not latencies or set(latencies) != {"type==1?0xff:1", "1"}:
        raise ValueError("Unexpected PAL cache store latency choices")
    instruction, data = get_match(r"type==1\?(0x[0-9a-f]+):(\d+)", latencies[0],
                                  "PAL store latency selection", full=True).groups()
    hints = get_match(
        r"if\(type==2\)\{info->store_hints=(\(1<<\d+\)(?:\|\(1<<\d+\))*);"
        r"info->load_hints=(\(1<<\d+\)(?:\|\(1<<\d+\))*);\}switch",
        selector, "Merced PAL cache hint fields")

    lifted = recognize(pal, "pal_cache_info", """
        uint64_t level = env->gr[IA64_PAL_GR_ARG1];
        uint64_t cache_type = env->gr[IA64_PAL_GR_ARG2];
        IA64PalCacheInfo info;
        if (env->gr[IA64_PAL_GR_ARG3] != 0 ||
            !pal_cache_info_for_model(env, level, cache_type, &info)) {
            env->gr[IA64_PAL_GR_STATUS] = PAL_STATUS_INVALID_ARGUMENT;
            env->gr[IA64_PAL_GR_RESULT1] = 0;
            env->gr[IA64_PAL_GR_RESULT2] = 0;
            env->gr[IA64_PAL_GR_RESULT3] = 0;
            return;
        }
        env->gr[IA64_PAL_GR_STATUS] = PAL_STATUS_SUCCESS;
        env->gr[IA64_PAL_GR_RESULT1] = @config1@;
        env->gr[IA64_PAL_GR_RESULT2] = @config2@;
        env->gr[IA64_PAL_GR_RESULT3] = 0;
        """, config1=r"[^;]+", config2=r"[^;]+")

    fields = {
        "unified": "bool", "attribute": "uint8_t", "associativity": "uint8_t",
        "line_shift": "uint8_t", "stride_shift": "uint8_t", "store_latency": "uint8_t",
        "load_latency": "uint8_t", "store_hints": "uint8_t", "load_hints": "uint8_t",
        "size": "uint32_t", "alias_boundary": "uint8_t", "tag_lsb": "uint8_t",
        "tag_msb": "uint8_t",
    }
    if members != fields:
        raise ValueError("PAL cache descriptor widths changed")

    def word(terms):
        items = []
        for term in terms.split("|"):
            if term == "(info.unified?1ULL:0ULL)":
                items.append("(d.unified.zeroExtend 64)")
            elif term == "info.size":
                items.append("(d.size.zeroExtend 64)")
            else:
                member, shift = get_match(r"\(\(uint64_t\)info\.(\w+)<<(\d+)\)", term,
                                          "PAL descriptor shift", full=True).groups()
                if member not in members or int(shift) >= 64:
                    raise ValueError("Invalid PAL cache descriptor shift")
                member = "memory_attribute" if member == "attribute" else member
                items.append(f"(d.{member}.zeroExtend 64 <<< ({shift} : Nat))")
        return " ||| ".join(items)

    def lift_hints(term):
        return " ||| ".join(f"(1 <<< ({shift} : Nat))" for shift in re.findall(r"<<(\d+)", term))

    replacements = {
        "CONFIG1": word(lifted["config1"]),
        "CONFIG2": word(lifted["config2"]),
        "STORE_HINTS": lift_hints(hints[1]),
        "LOAD_HINTS": lift_hints(hints[2]),
        "NO_STORE_LATENCY": instruction,
        "STORE_LATENCY": data,
    }
    text = (HERE / "PalCacheInfo.lean.inc").read_text(encoding="utf-8")
    return re.sub(r"@([A-Z_12]+)@", lambda match: replacements[match[1]], text)
