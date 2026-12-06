/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

typedef unsigned TCGv_i64;
typedef unsigned TCGv_vec;

enum { SRC_A, SRC_B, RESULT, FIRST_TEMP };
static unsigned next_temp = FIRST_TEMP;

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define g_assert assert

static TCGv_i64 tcg_temp_new_i64(void)
{
    return next_temp++;
}

#define RECORD_BIN(name)                                                    \
    static void tcg_gen_##name##_i64(TCGv_i64 d, TCGv_i64 a, TCGv_i64 b)      \
    {                                                                       \
        printf(#name " %u %u %u\n", d, a, b);                               \
    }

#define RECORD_IMM(name)                                                    \
    static void tcg_gen_##name##i_i64(TCGv_i64 d, TCGv_i64 a, uint64_t n)     \
    {                                                                       \
        printf(#name " %u %u #%" PRIu64 "\n", d, a, n);                     \
    }

#define RECORD_UN(name)                                                     \
    static void tcg_gen_##name##_i64(TCGv_i64 d, TCGv_i64 a)                  \
    {                                                                       \
        printf(#name " %u %u\n", d, a);                                     \
    }

RECORD_BIN(or)
RECORD_IMM(or)
RECORD_IMM(sub)
RECORD_IMM(clz)
RECORD_IMM(ctz)
RECORD_IMM(and)
RECORD_IMM(shl)
RECORD_IMM(shr)
RECORD_IMM(mul)
RECORD_UN(mov)
RECORD_UN(not)
RECORD_UN(ext8u)
RECORD_UN(ext16u)
RECORD_UN(bswap64)

static void tcg_gen_extract_i64(TCGv_i64 d, TCGv_i64 a, unsigned ofs,
                                unsigned width)
{
    printf("extract %u %u %u %u\n", d, a, ofs, width);
}

typedef struct {
    struct {
        TCGv_vec a, b, result;
    } simd;
} DisasContext;

enum { INDEX_op_dup_vec, INDEX_op_sari_vec, INDEX_op_cmp_vec, INDEX_op_ssadd_vec };
enum { TCG_TYPE_V64 = 64, MO_16 = 1, MO_64 = 3, TCG_COND_EQ = 8 };

static bool tcg_op_supported(int operation, int type, unsigned flags)
{
    assert(operation == INDEX_op_dup_vec && type == TCG_TYPE_V64 && flags == 0);
    return true;
}

static int tcg_can_emit_vec_op(int operation, int type, unsigned width)
{
    assert(operation >= INDEX_op_sari_vec && operation <= INDEX_op_ssadd_vec);
    assert(type == TCG_TYPE_V64 && width == MO_16);
    return 1;
}

static TCGv_vec tcg_temp_new_vec(int type)
{
    assert(type == TCG_TYPE_V64);
    return next_temp++;
}

static void tcg_gen_dup_i64_vec(unsigned width, TCGv_vec d, TCGv_i64 a)
{
    assert(width == MO_64);
    printf("copy %u %u\n", d, a);
}

static void tcg_gen_mov_vec(TCGv_vec d, TCGv_vec a)
{
    printf("copy %u %u\n", d, a);
}

static void tcg_gen_ssadd_vec(unsigned width, TCGv_vec d, TCGv_vec a,
                              TCGv_vec b)
{
    assert(width == MO_16);
    printf("ssadd %u %u %u\n", d, a, b);
}

static void tcg_gen_sari_vec(unsigned width, TCGv_vec d, TCGv_vec a, unsigned n)
{
    assert(width == MO_16);
    printf("sari %u %u %u\n", d, a, n);
}

static void tcg_gen_cmp_vec(int cond, unsigned width, TCGv_vec d, TCGv_vec a,
                            TCGv_vec b)
{
    assert(cond == TCG_COND_EQ && width == MO_16);
    printf("cmp %u %u %u\n", d, a, b);
}

static void tcg_gen_bitsel_vec(unsigned width, TCGv_vec d, TCGv_vec m,
                               TCGv_vec a, TCGv_vec b)
{
    assert(width == MO_16);
    printf("bitsel %u %u %u %u\n", d, m, a, b);
}

static bool tcg_gen_mov_vec_i64(TCGv_i64 d, TCGv_vec a)
{
    printf("copy %u %u\n", d, a);
    return true;
}

/* The scratch transfer is outside the direct vector-register route. */
#define tcg_gen_st_vec(...) abort()
#define tcg_gen_ld_i64(...) abort()

#undef NULL
#define NULL 0

typedef struct {
    unsigned destination, source1, source2, immediate;
} IA64SimdOperands;

typedef struct {
    unsigned opcode;
    struct {
        IA64SimdOperands simd;
    } operands;
} Ia64Instruction;

static const TCGv_i64 cpu_gr[] = { [8] = SRC_A, [9] = SRC_B, [10] = RESULT };

static TCGv_i64 ia64_gr_src(unsigned reg)
{
    assert(reg == 8 || reg == 9);
    return cpu_gr[reg];
}

static void ia64_gen_gr_nat_from_1(const Ia64Instruction *insn, unsigned d,
                                   unsigned a)
{
    (void)insn;
    (void)d;
    (void)a;
}

static void ia64_gen_gr_nat_from_2(const Ia64Instruction *insn, unsigned d,
                                   unsigned a, unsigned b)
{
    (void)insn;
    (void)d;
    (void)a;
    (void)b;
}

static unsigned tcg_constant_i32(unsigned n)
{
    return n;
}

static void gen_helper_simd_pshladd2(TCGv_i64 d, TCGv_i64 a, TCGv_i64 b,
                                     unsigned count)
{
    (void)d;
    (void)a;
    (void)b;
    (void)count;
    abort();
}

#include "emitters.inc"

static void record_form(const char *name, unsigned opcode, unsigned immediate)
{
    DisasContext ctx = { 0 };
    Ia64Instruction insn = {
        .opcode = opcode,
        .operands.simd = { 10, 8, 9, immediate },
    };

    next_temp = FIRST_TEMP;
    printf("form %s\n", name);
    emit(&ctx, &insn);
}

int main(void)
{
    unsigned mode;
    char name[16];

    for (unsigned i = 0; i < ARRAY_SIZE(permutations); i++) {
        record_form(permutations[i].name, permutations[i].opcode, 0);
    }
    for (unsigned i = 0; i < ARRAY_SIZE(zero_scans); i++) {
        record_form(zero_scans[i].name, zero_scans[i].opcode, 0);
    }
    for (mode = 0; mode < 12; mode++) {
        if (mode == 0 || mode >= 8) {
            snprintf(name, sizeof(name), "mux1_%x", mode);
            record_form(name, IA64_OP_MUX1, mode);
        }
    }
    for (mode = 0; mode < 256; mode++) {
        snprintf(name, sizeof(name), "mux2_%02x", mode);
        record_form(name, IA64_OP_MUX2, mode);
    }
    for (mode = 1; mode <= 3; mode++) {
        snprintf(name, sizeof(name), "pshladd2_%u", mode);
        record_form(name, IA64_OP_PSHLADD2, mode);
    }
    return EXIT_SUCCESS;
}
