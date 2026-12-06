# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate mathematical definitions of the common pure TCG count helpers."""

from Integer import check as c
from SlotControl import check


def check_semantics(root):
    runtime = check.load(root, "accel/tcg/tcg-runtime.c")
    helpers = c.compact(runtime)
    math = check.load(root, "include/qemu/host-utils.h")
    c.require("uint64_tHELPER(ctpop_i64)(uint64_targ){returnctpop64(arg);}" in helpers
              and c.compact(c.function(math, "ctpop64")) == "return__builtin_popcountll(val);",
              "Changed generic i64 ctpop mathematical semantics")
    c.require("uint64_tHELPER(clz_i64)(uint64_targ,uint64_tzero_val){returnarg?clz64(arg):zero_val;}"
              in helpers
              and c.compact(c.function(math, "clz64")) == "returnval?__builtin_clzll(val):64;",
              "Changed generic i64 clz mathematical semantics or zero-result argument")
