# SPDX-License-Identifier: GPL-2.0-or-later
"""Source recognition for IA-64 whole-function contracts."""

import re

from Decode.check import get_match

CPU = "target/ia64/cpu.h"
MMU = "target/ia64/arch/mmu.c"
RSE = "target/ia64/arch/rse.c"
PAL = "target/ia64/arch/pal.c"
FP = "target/ia64/arch/fp.c"
SYSTEM = "target/ia64/arch/system.c"
FPREG = "target/ia64/fpreg.h"
INTERNALS = "target/ia64/internals.h"

TCG_HELPERS = "target/ia64/helper.h"


def compact(text):
    return re.sub(r"\s+", "", text)


def function(source, name, result, signature):
    space = r"\s*" if result.endswith(r"\*") else r"\s+"
    arguments, body = get_match(
        rf"\b{result}{space}{name}\s*\(([^{{}};]*)\)\s*\{{(.*?)^}}",
        source, name).groups()
    if compact(arguments) != compact(signature):
        raise ValueError(f"unexpected signature for {name}")
    return body


def macros(source):
    return dict(re.findall(r"(?m)^#define (IA64_\w+)\s+([^\n]+)", source))


def expand(body, values):
    def substitute(match):
        value = values.get(match[0])
        if value is None:
            raise ValueError(f"missing scalar constant {match[0]}")
        return f"({expand(value, values)})"

    return re.sub(r"\bIA64_\w+\b", substitute, body)


def check_definition(source, name, result, signature, c_body):
    if compact(function(source, name, result, signature)) != compact(c_body):
        raise ValueError(f"unrecognized body for {name}")
