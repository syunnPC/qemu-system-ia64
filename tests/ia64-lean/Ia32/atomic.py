# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind locked scalar logic to the TCG atomic and serial memory paths."""

import check as bridge


def projections(sources, body, require_same):
    source = "tcg/tcg-op-ldst.c"
    tcg = sources[source]
    adapter = sources["target/ia64/ia32/translate-adapter.h"]
    op_mem = sources["include/tcg/tcg-op-mem.h"]
    atomic = sources["include/qemu/atomic.h"]
    emitter = "target/i386/tcg/emit.c.inc"
    helpers = sources["accel/tcg/atomic_template.h"]
    bridge.get_match(
        r"gen_helper_alat_ensure_exclusive\(tcg_env\);\s*"
        r"name\(result, addr, value, mmu_idx, memop\);\s*"
        r"gen_helper_notify_alat_store\(tcg_env\);",
        bridge.macro(adapter, r"IA64_IA32_DEFINE_ATOMIC2\(name, type\)"), "IA-32 locked ALAT route"
    )
    bridge.get_match(r"N##_##S##_chk\(r, tcgv_va_temp\(a\), v, i, m, TCG_TYPE_VA\);",
                     bridge.macro(op_mem, r"DEF_ATOMIC2\(N, S\)"), "atomic checked TCG operation")
    dispatch = bridge.macro(tcg, r"GEN_ATOMIC_HELPER\(NAME, OP, NEW\)")
    for size, suffix in ((8, "b"), (16, "w_le"), (32, "l_le")):
        endian = r" \| MO_LE" if size != 8 else ""
        bridge.get_match(rf"\[MO_{size}{endian}\] = gen_helper_atomic_##NAME##{suffix},",
                         dispatch, f"locked scalar {size}-bit helper selector")
    bridge.get_match(
        r"tcg_gen_atomic_##NAME##_i64_chk.*?if \(tcg_ctx->gen_tb->cflags & CF_PARALLEL\) \{\s*"
        r"do_atomic_op_i64\(ret, addr, val, idx, memop, table_##NAME\);\s*}\s*else \{\s*"
        r"do_nonatomic_op_i64\(ret, addr, val, idx, memop, NEW,\s*tcg_gen_##OP##_i64\);",
        dispatch, "parallel and exclusive locked execution"
    )
    serial = body(sources, source, "do_nonatomic_op_i64")
    bridge.get_match(
        r"tcg_gen_qemu_ld_i64_int\(t1, addr, idx, memop\);\s*tcg_gen_ext_i64\(t2, val, memop\);\s*"
        r"gen\(t2, t1, t2\);\s*tcg_gen_qemu_st_i64_int\(t2, addr, idx, memop\);\s*"
        r"tcg_gen_ext_i64\(ret, \(new_val \? t2 : t1\), memop\);",
        serial, "exclusive locked load/compute/store/return"
    )
    bridge.get_match(
        r"tcg_gen_extrl_i64_i32\(v32, val\);\s*"
        r"do_atomic_op_i32\(r32, addr, v32, idx, memop & ~MO_SIGN, table\);\s*"
        r"tcg_temp_free_i32\(v32\);\s*tcg_gen_extu_i32_i64\(ret, r32\);",
        body(sources, source, "do_atomic_op_i64"), "parallel scalar operand and return extension"
    )
    bridge.get_match(
        r"gen = table\[memop & \(MO_SIZE \| MO_BSWAP\)\];.*?"
        r"gen\(ret, tcg_env, a64, val, tcg_constant_i32\(oi\)\);",
        body(sources, source, "do_atomic_op_i32"), "parallel scalar host helper dispatch"
    )
    bridge.get_match(r"haddr = atomic_mmu_lookup\(env_cpu\(env\), addr, oi, DATA_SIZE, retaddr\);\s*"
                     r"ret = qatomic_##X\(haddr, val\);.*?return ret;",
                     helpers.replace("\\\n", " "), "native-endian atomic primitive")

    bridge.get_match(r"#if DATA_SIZE == 1\s*# define END\s*#elif HOST_BIG_ENDIAN\s*"
                     r"# define END  _be\s*#else\s*# define END  _le",
                     helpers, "little-endian host helper suffix")
    memop = sources["include/exec/memop.h"]
    for size, alias in ((8, "UB"), (16, "UW"), (32, "UL")):
        bridge.get_match(rf"\bMO_{alias}\s*=\s*MO_{size},", memop, f"unsigned {size}-bit memop")
        bridge.get_match(rf"case MO_{alias}:\s*tcg_gen_ext{size}u_i64\(ret, val\);",
                         body(sources, source, "tcg_gen_ext_i64"),
                         f"unsigned {size}-bit scalar extension")
    widths = ((0, "uint8_t"), (1, "uint16_t"), (2, "uint32_t"))
    for operation, operator in (("and", "&"), ("or", "|"), ("xor", "^")):
        mnemonic = operation.upper()
        name = f"tcg_gen_atomic_{operation}_fetch_i64"
        decl = body(sources, emitter, f"gen_{mnemonic}")
        bridge.get_match(
            rf"if \(s->prefix & PREFIX_LOCK\) \{{\s*tcg_gen_atomic_{operation}_fetch_tl\("
            r"s->T0, s->A0, s->T1,\s*s->mem_index, ot \| MO_LE \|\s*X86_MEMOP_ALIGNMENT\(s, ot\)\);",
            decl, f"{mnemonic} locked data operation"
        )
        bridge.get_match(rf"#define tcg_gen_atomic_{operation}_fetch_tl {name}",
                         sources["include/tcg/tcg-op.h"], f"{mnemonic} target-long dispatch")
        bridge.get_match(rf"IA64_IA32_DEFINE_ATOMIC2\({name}, TCGv_i64\)",
                         adapter, f"{mnemonic} IA-64 adapter binding")
        require_same(bridge.macro(adapter, name).split(name, 1)[1], f"ia64_ia32_{name}",
                     f"{mnemonic} IA-64 adapter alias")
        bridge.get_match(rf"DEF_ATOMIC2\(tcg_gen_atomic_{operation}_fetch, i64\)",
                         op_mem, f"{mnemonic} checked wrapper")
        new = bridge.get_match(rf"GEN_ATOMIC_HELPER\({operation}_fetch, {operation}, ([01])\)",
                               tcg, f"{mnemonic} exclusive result selection")[1]
        bridge.get_match(rf"GEN_ATOMIC_HELPER\({operation}_fetch\)", helpers,
                         f"{mnemonic} host helper instantiation")
        require_same(bridge.macro(atomic, rf"qatomic_{operation}_fetch\(ptr, n\)").split(")", 1)[1],
                     f"__atomic_{operation}_fetch(ptr, n, __ATOMIC_SEQ_CST)",
                     f"{mnemonic} atomic builtin with new value")
        code = [f"uint64_t cLocked{operation.title()}(uint8_t width, uint64_t old, uint64_t operand, bool parallel) {{"]
        for tag, ctype in widths:
            code.append(f"  if (width == {tag}) {{")
            code.append(f"    {ctype} prior = old, input = operand;")
            code.append(f"    {ctype} next = prior {operator} input;")
            # Project the new value returned by the little-endian host builtin,
            # or the value selected by NEW after the serial store.
            code.append(f"    return parallel || {new} ? next : prior;")
            code.append("  }")
        yield "\n".join([*code, "  return 0;", "}"])
