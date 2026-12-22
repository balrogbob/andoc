/*
 * AndoC runtime: arithmetic on _BitInt(N) wider than 64 bits. src/bitint.c
 * generates the calls; src/bitint_limbs.h describes the operands: arrays of
 * 64-bit limbs whose width is a signed count, negative for signed types.
 *
 * Every result argument comes as (r, rbits, rn): rn limbs are written, all
 * bits defined. The results of add, sub, and, or, xor, not, ext, shl and shr
 * may be the object an operand is read from; those of mul, div and mod must
 * not overlap an operand. Undefined operations (division by zero, a shift
 * count of at least the width, a floating value out of range) do not trap;
 * their results are unspecified.
 */
#include "../src/bitint_limbs.h"

typedef uint64_t *dst;
typedef const uint64_t *src;

void __andoc_bi_add(dst r, int rbits, int rn, src a, int abits, src b, int bbits) {
    bi_addsub(r, rbits, rn, a, abits, b, bbits, 0);
}

void __andoc_bi_sub(dst r, int rbits, int rn, src a, int abits, src b, int bbits) {
    bi_addsub(r, rbits, rn, a, abits, b, bbits, 1);
}

#define BITWISE(name, op)                                                             \
    void name(dst r, int rbits, int rn, src a, int abits, src b, int bbits) {         \
        bi_src x, y;                                                                  \
        int n = BI_LIMBS(rbits), i = 0, m;                                            \
        bi_open(&x, a, abits);                                                        \
        bi_open(&y, b, bbits);                                                        \
        m = x.n < y.n ? x.n - 1 : y.n - 1;                                            \
        if (m > n)                                                                    \
            m = n;                                                                    \
        for (; i < m; i++)                                                            \
            r[i] = a[i] op b[i];                                                      \
        for (; i < n; i++)                                                            \
            r[i] = bi_get(&x, i) op bi_get(&y, i);                                    \
        bi_close(r, rbits, rn);                                                       \
    }
BITWISE(__andoc_bi_and, &)
BITWISE(__andoc_bi_or, |)
BITWISE(__andoc_bi_xor, ^)

/* r = a converted to the type of r. */
void __andoc_bi_ext(dst r, int rbits, int rn, src a, int abits) {
    bi_src x;
    int n = BI_LIMBS(rbits), i;
    bi_open(&x, a, abits);
    for (i = 0; i < n; i++)
        r[i] = bi_get(&x, i);
    bi_close(r, rbits, rn);
}

void __andoc_bi_not(dst r, int rbits, int rn, src a, int abits) {
    bi_src x;
    int n = BI_LIMBS(rbits), i;
    bi_open(&x, a, abits);
    for (i = 0; i < n; i++)
        r[i] = ~bi_get(&x, i);
    bi_close(r, rbits, rn);
}

void __andoc_bi_mul(dst r, int rbits, int rn, src a, int abits, src b, int bbits) {
    bi_mul(r, rbits, rn, a, abits, b, bbits);
}

void __andoc_bi_shl(dst r, int rbits, int rn, src a, int abits, unsigned count) {
    bi_shl(r, rbits, rn, a, abits, count);
}

void __andoc_bi_shr(dst r, int rbits, int rn, src a, int abits, unsigned count) {
    bi_shr(r, rbits, rn, a, abits, count);
}

int __andoc_bi_cmp(src a, int abits, src b, int bbits) {
    return bi_cmp(a, abits, b, bbits);
}

/* Whether a != 0. */
int __andoc_bi_test(src a, int abits) {
    bi_src x;
    int i;
    bi_open(&x, a, abits);
    if (x.top)
        return 1;
    for (i = 0; i < x.n - 1; i++)
        if (a[i])
            return 1;
    return 0;
}

/* Up to SMALL bits the scratch digits are a fixed array; above, they are a
 * variable length array of the size needed (at most 24 KiB). */
#define SMALL 1024

static void divide_large(dst q, dst rem, int rbits, int rn, src a, int abits, src b, int bbits) {
    uint32_t scratch[BI_DIV_SCRATCH(abits, bbits)];
    bi_divmod(q, rem, rbits, rn, a, abits, b, bbits, scratch);
}

static void divide(dst q, dst rem, int rbits, int rn, src a, int abits, src b, int bbits) {
    if (BI_ABS(abits) <= SMALL && BI_ABS(bbits) <= SMALL) {
        uint32_t scratch[BI_DIV_SCRATCH(SMALL, SMALL)];
        bi_divmod(q, rem, rbits, rn, a, abits, b, bbits, scratch);
    } else {
        divide_large(q, rem, rbits, rn, a, abits, b, bbits);
    }
}

void __andoc_bi_div(dst r, int rbits, int rn, src a, int abits, src b, int bbits) {
    divide(r, 0, rbits, rn, a, abits, b, bbits);
}

void __andoc_bi_mod(dst r, int rbits, int rn, src a, int abits, src b, int bbits) {
    divide(0, r, rbits, rn, a, abits, b, bbits);
}
