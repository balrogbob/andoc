/*
 * AndoC runtime: conversions between _BitInt(N) wider than 64 bits and the
 * floating types; see runtime/bitint.c for the operands. To floating point:
 * rounded once, to nearest even, and infinity when out of range. From
 * floating point: truncated toward zero.
 */
#include "../src/bitint_limbs.h"

double __andoc_bi_to_double(const uint64_t *a, int abits) {
    union { double d; uint64_t u; } x;
    uint64_t m[2];
    int e, neg = bi_round(a, abits, 53, m, &e);
    x.d = (double)(int64_t)m[0];
    if (m[0]) {
        if ((x.u >> 52) + (uint64_t)e >= 2047)
            x.u = (uint64_t)2047 << 52;
        else
            x.u += (uint64_t)e << 52;
    }
    x.u |= (uint64_t)neg << 63;
    return x.d;
}

float __andoc_bi_to_float(const uint64_t *a, int abits) {
    union { float f; uint32_t u; } x;
    uint64_t m[2];
    int e, neg = bi_round(a, abits, 24, m, &e);
    x.f = (float)(int32_t)m[0];
    if (m[0]) {
        if ((x.u >> 23) + (uint32_t)e >= 255)
            x.u = (uint32_t)255 << 23;
        else
            x.u += (uint32_t)e << 23;
    }
    x.u |= (uint32_t)neg << 31;
    return x.f;
}

void __andoc_bi_from_double(uint64_t *r, int rbits, int rn, double d) {
    union { double d; uint64_t u; } x;
    int e;
    uint64_t m;
    x.d = d;
    e = (int)(x.u >> 52 & 2047);
    m = (x.u & (((uint64_t)1 << 52) - 1)) | (uint64_t)1 << 52;
    if (e < 1023 || e == 2047)
        m = 0, e = 1075;
    bi_from_parts(r, rbits, rn, m, 0, e - 1075, (int)(x.u >> 63));
}

/* long double goes through memory, as its two 64-bit halves, because one
 * archive serves targets with different formats: x87 has the 64-bit
 * significand in the low half and sign and exponent in the low 16 bits of the
 * high one; binary128 has sign, exponent and the top 48 fraction bits in the
 * high one. */

/* The value of bit e of the leading digit, biased; *m is |a| rounded. */
static int round_long(const uint64_t *a, int abits, int prec, uint64_t m[2], int *neg, int *len) {
    int e;
    *neg = bi_round(a, abits, prec, m, &e);
    *len = m[1] ? 128 - bi_clz64(m[1]) : m[0] ? 64 - bi_clz64(m[0]) : 0;
    e += *len - 1 + 16383;
    return e > 32767 ? 32767 : e;
}

void __andoc_bi_to_x87(uint64_t *out, const uint64_t *a, int abits) {
    uint64_t m[2];
    int neg, len, e = round_long(a, abits, 64, m, &neg, &len);
    if (len == 0)
        e = 0;
    else if (len == 65 || e == 32767)
        m[0] = (uint64_t)1 << 63;
    else
        m[0] <<= 64 - len;
    out[0] = m[0];
    /* only 10 bytes are value; the padding is written as zeros */
    out[1] = (uint64_t)e | (uint64_t)neg << 15;
}

void __andoc_bi_to_quad(uint64_t *out, const uint64_t *a, int abits) {
    uint64_t m[2];
    int neg, len, e = round_long(a, abits, 113, m, &neg, &len);
    if (len == 0) {
        e = 0;
    } else if (len == 114 || e == 32767) {
        m[0] = m[1] = 0;
    } else if (len <= 49) {
        m[1] = m[0] << (49 - len);
        m[0] = 0;
    } else if (len < 113) {
        int s = 113 - len;
        m[1] = m[1] << s | m[0] >> (64 - s);
        m[0] <<= s;
    }
    out[0] = m[0];
    out[1] = (m[1] & (((uint64_t)1 << 48) - 1)) | (uint64_t)e << 48 | (uint64_t)neg << 63;
}

void __andoc_bi_from_x87(uint64_t *r, int rbits, int rn, const uint64_t *d) {
    int e = (int)(d[1] & 32767), neg = (int)(d[1] >> 15 & 1);
    if (e < 16383 || e == 32767)
        bi_from_parts(r, rbits, rn, 0, 0, 0, 0);
    else
        bi_from_parts(r, rbits, rn, d[0], 0, e - 16383 - 63, neg);
}

void __andoc_bi_from_quad(uint64_t *r, int rbits, int rn, const uint64_t *d) {
    int e = (int)(d[1] >> 48 & 32767), neg = (int)(d[1] >> 63);
    uint64_t hi = (d[1] & (((uint64_t)1 << 48) - 1)) | (uint64_t)1 << 48;
    if (e < 16383 || e == 32767)
        bi_from_parts(r, rbits, rn, 0, 0, 0, 0);
    else
        bi_from_parts(r, rbits, rn, d[0], hi, e - 16383 - 112, neg);
}
