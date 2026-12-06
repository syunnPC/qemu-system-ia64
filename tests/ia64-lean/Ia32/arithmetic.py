# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind ADD and SUB/CMP data results to the shared integer emitter."""

import check as bridge


def projections(sources, body, require_same):
    emit = "target/i386/tcg/emit.c.inc"
    require_same(body(sources, emit, "prepare_update2_cc"),
                 "decode->cc_src = s->T1; decode->cc_dst = s->T0; decode->cc_op = op;",
                 "two-operand lazy flag data")
    for op, operator in (("add", "+"), ("sub", "-")):
        bridge.get_match(
            rf"}} else \{{\s*(?:tcg_gen_mov_tl\(s->cc_srcT, s->T0\);\s*)?"
            rf"tcg_gen_{op}_tl\(s->T0, s->T0, s->T1\);\s*}}\s*"
            rf"prepare_update2_cc\(decode, s, CC_OP_{op.upper()}B \+ ot\);\s*$",
            body(sources, emit, f"gen_{op.upper()}"), f"unlocked {op} emitter")
        bridge.get_match(rf"^#define tcg_gen_{op}_tl\s+tcg_gen_{op}_i64$",
                         sources["include/tcg/tcg-op.h"], f"{op} backend alias")
        require_same(body(sources, "tcg/tcg-op.c", f"tcg_gen_{op}_i64"),
                     f"tcg_gen_op3_i64(INDEX_op_{op}, ret, arg1, arg2);", f"{op} TCG opcode")
        yield f"uint64_t c{op.title()}Value(uint64_t lhs, uint64_t rhs) {{ return lhs {operator} rhs; }}"


def flag_projections(sources, body, require_same):
    cpu = sources["target/i386/cpu.h"]
    for name in (r"MAJ_INV1\(a, b, c\)", r"ADD_COUT_VEC\(op1, op2, result\)",
                 r"SUB_COUT_VEC\(op1, op2, result\)"):
        yield bridge.macro(cpu, name)
    helper = "target/i386/tcg/helper-tcg.h"
    lshift = body(sources, helper, "lshift")
    require_same(lshift, "if (n >= 0) { return x << n; } else { return x >> (-n); }",
                 "condition-code constant shift")
    template = sources["target/i386/tcg/cc_helper_template.h.inc"]
    cc = sources["target/i386/tcg/cc_helper.c"]
    for shift, suffix in enumerate(("b", "w", "l")):
        bridge.get_match(rf"#define SHIFT {shift}\n#include \"cc_helper_template.h.inc\"\n#undef SHIFT",
                         cc, f"scalar condition code template width {shift}")
        width = 8 << shift
        ctype = bridge.get_match(
            rf"#(?:if|elif) DATA_BITS == {width}\s*#define SUFFIX {suffix}\s*#define DATA_TYPE (uint\d+_t)",
            template, f"condition code ABI width {width}"
        )[1]
        for name, signature in (
            ("cout", "DATA_TYPE carries"), ("add", "DATA_TYPE dst, DATA_TYPE src1"),
            ("sub", "DATA_TYPE dst, DATA_TYPE src2"),
        ):
            code = bridge.get_match(
                rf"glue\(compute_aco_{name}, SUFFIX\)\({signature}\)\s*\{{([^}}]*)}}",
                template, f"{name} condition code template"
            )[1].replace("DATA_TYPE", ctype).replace("DATA_BITS", str(width)).replace(
                "glue(compute_aco_cout, SUFFIX)", f"compute_aco_cout{suffix}"
            )
            if name == "cout":
                # The unsigned lane fits in the positive range of target_long.
                distance = 12 - width
                operator = "<<" if distance >= 0 else ">>"
                code = code.replace(f"lshift(carries, 12 - {width})",
                                    f"((uint64_t)carries {operator} {abs(distance)})")
            yield f"uint32_t compute_aco_{name}{suffix}({signature.replace('DATA_TYPE', ctype)}) {{ {code} }}"
        for operation, operator in (("add", "+"), ("sub", "-")):
            bridge.get_match(
                rf"case CC_OP_{operation.upper()}{suffix.upper()}:\s*flags = "
                rf"compute_aco_{operation}{suffix}\(dst, src1\);\s*goto psz_{suffix};",
                cc, f"{operation} {width}-bit deferred flags"
            )
            name = f"c{operation.title()}Aco{width}"
            yield (f"uint32_t {name}({ctype} lhs, {ctype} rhs) {{ "
                   f"return compute_aco_{operation}{suffix}(lhs {operator} rhs, rhs); }}")
