/* bitint_limbs.h - multi-word integer arithmetic for _BitInt(N), N > 64.
 *
 * Shared by the runtime (runtime/bitint.c, compiled by andoc) and the
 * compiler's constant evaluator (src/bitint.c, compiled by the host). Only
 * stdint.h is needed; no __int128.
 *
 * A value is an array of 64-bit limbs, least significant first. Its width is
 * given as a signed bit count `bits`: positive for an unsigned type of that
 * many bits, negative for a signed one. The unused bits of the top limb have
 * unspecified values on input, as the x86-64 and AArch64 ABIs allow, so every
 * reader extends the top limb first. Results are written with all their bits
 * defined: `rn` limbs, sign- or zero-extended from the result's width.
 */
#ifndef ANDOC_BITINT_LIMBS_H
#define ANDOC_BITINT_LIMBS_H

#include <stdint.h>

#define BI_ABS(bits) ((bits) < 0 ? -(bits) : (bits))
#define BI_LIMBS(bits) ((BI_ABS(bits) + 63) / 64)

/* v's low (bits mod 64) bits, extended; v itself for whole limbs. */
static uint64_t bi_top(uint64_t v, int bits) {
    int k = BI_ABS(bits) & 63;
    if (k == 0)
        return v;
    k = 64 - k;
    return bits < 0 ? (uint64_t)((int64_t)(v << k) >> k) : v << k >> k;
}

/* An operand: n - 1 plain limbs, then `top`, then `fill` for ever. */
typedef struct {
    const uint64_t *p;
    int n;
    uint64_t top, fill;
} bi_src;

static void bi_open(bi_src *s, const uint64_t *p, int bits) {
    s->p = p;
    s->n = BI_LIMBS(bits);
    s->top = bi_top(p[s->n - 1], bits);
    s->fill = bits < 0 ? (uint64_t)((int64_t)s->top >> 63) : 0;
}

static uint64_t bi_get(const bi_src *s, int i) {
    return i < s->n - 1 ? s->p[i] : i == s->n - 1 ? s->top : s->fill;
}

/* Extends r, whose BI_LIMBS(bits) limbs are set, to rn limbs. */
static void bi_close(uint64_t *r, int bits, int rn) {
    int n = BI_LIMBS(bits);
    uint64_t t = bi_top(r[n - 1], bits);
    r[n - 1] = t;
    t = bits < 0 ? (uint64_t)((int64_t)t >> 63) : 0;
    for (; n < rn; n++)
        r[n] = t;
}

/* r = a + b (sub = 0) or a - b (sub = 1). r may be a or b. */
static void bi_addsub(uint64_t *r, int rbits, int rn, const uint64_t *a, int abits,
                      const uint64_t *b, int bbits, int sub) {
    bi_src x, y;
    int n = BI_LIMBS(rbits), i = 0, m;
    uint64_t c = 0;
    bi_open(&x, a, abits);
    bi_open(&y, b, bbits);
    m = x.n < y.n ? x.n - 1 : y.n - 1;
    if (m > n)
        m = n;
    if (sub) {
        for (; i < m; i++) {
            uint64_t u = a[i], v = b[i], d = u - v, e = d - c;
            c = (u < v) | (d < c);
            r[i] = e;
        }
        for (; i < n; i++) {
            uint64_t u = bi_get(&x, i), v = bi_get(&y, i), d = u - v, e = d - c;
            c = (u < v) | (d < c);
            r[i] = e;
        }
    } else {
        for (; i < m; i++) {
            uint64_t u = a[i], s = u + b[i], t = s + c;
            c = (s < u) | (t < s);
            r[i] = t;
        }
        for (; i < n; i++) {
            uint64_t u = bi_get(&x, i), s = u + bi_get(&y, i), t = s + c;
            c = (s < u) | (t < s);
            r[i] = t;
        }
    }
    bi_close(r, rbits, rn);
}

/* High half of a 64 x 64 bit product. */
#ifdef __has_builtin
#if __has_builtin(__builtin_andoc_umulh)
#define bi_mulh(x, y) __builtin_andoc_umulh(x, y)
#endif
#endif
#ifndef bi_mulh
static uint64_t bi_mulh(uint64_t x, uint64_t y) {
    uint64_t xl = (uint32_t)x, xh = x >> 32, yl = (uint32_t)y, yh = y >> 32;
    uint64_t ll = xl * yl, lh = xl * yh, hl = xh * yl;
    uint64_t mid = (ll >> 32) + (uint32_t)lh + (uint32_t)hl;
    return xh * yh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}
#endif

/* r = a * b. r must not overlap a or b. */
static void bi_mul(uint64_t *r, int rbits, int rn, const uint64_t *a, int abits,
                   const uint64_t *b, int bbits) {
    bi_src x, y;
    int n = BI_LIMBS(rbits), i, j;
    bi_open(&x, a, abits);
    bi_open(&y, b, bbits);
    for (i = 0; i < n; i++)
        r[i] = 0;
    /* The product of the limbs read as unsigned numbers. */
    for (i = 0; i < x.n && i < n; i++) {
        uint64_t u = i < x.n - 1 ? a[i] : x.top, c = 0;
        int m = y.n - 1 < n - i ? y.n - 1 : n - i;
        uint64_t *w = r + i;
        if (u == 0)
            continue;
        for (j = 0; j < m; j++) {
            uint64_t v = b[j], lo = u * v, hi = bi_mulh(u, v), t = w[j];
            lo += c;
            hi += lo < c;
            lo += t;
            hi += lo < t;
            w[j] = lo;
            c = hi;
        }
        if (j < n - i) {
            uint64_t lo = u * y.top, hi = bi_mulh(u, y.top), t = w[j];
            lo += c;
            hi += lo < c;
            lo += t;
            hi += lo < t;
            w[j++] = lo;
            if (j < n - i)
                w[j] = hi;
        }
    }
    /* A negative operand was read as itself plus 2^(64 * its limbs). */
    if (x.fill) {
        uint64_t c = 0;
        for (i = x.n; i < n; i++) {
            uint64_t u = r[i], v = bi_get(&y, i - x.n), d = u - v;
            r[i] = d - c;
            c = (u < v) | (d < c);
        }
    }
    if (y.fill) {
        uint64_t c = 0;
        for (i = y.n; i < n; i++) {
            uint64_t u = r[i], v = i - y.n < x.n ? bi_get(&x, i - y.n) : 0, d = u - v;
            r[i] = d - c;
            c = (u < v) | (d < c);
        }
    }
    bi_close(r, rbits, rn);
}

/* r = a << count, 0 <= count < width. r may be a. */
static void bi_shl(uint64_t *r, int rbits, int rn, const uint64_t *a, int abits, unsigned count) {
    bi_src x;
    int n = BI_LIMBS(rbits), w, b = count & 63, i;
    bi_open(&x, a, abits);
    count = count > 0x7fffffc0u ? 0x7fffffc0u : count;
    w = (int)(count >> 6);
    for (i = n - 1; i >= 0; i--) {
        uint64_t hi = i >= w ? bi_get(&x, i - w) : 0;
        if (b)
            hi = hi << b | (i > w ? bi_get(&x, i - w - 1) >> (64 - b) : 0);
        r[i] = hi;
    }
    bi_close(r, rbits, rn);
}

/* r = a >> count: arithmetic for a signed a. r may be a. */
static void bi_shr(uint64_t *r, int rbits, int rn, const uint64_t *a, int abits, unsigned count) {
    bi_src x;
    int n = BI_LIMBS(rbits), w, b = count & 63, i;
    bi_open(&x, a, abits);
    count = count > 0x3fffffc0u ? 0x3fffffc0u : count;
    w = (int)(count >> 6);
    for (i = 0; i < n; i++) {
        uint64_t lo = bi_get(&x, i + w);
        if (b)
            lo = lo >> b | bi_get(&x, i + w + 1) << (64 - b);
        r[i] = lo;
    }
    bi_close(r, rbits, rn);
}

/* -1, 0 or 1 as a < b, a == b, a > b (the mathematical values). */
static int bi_cmp(const uint64_t *a, int abits, const uint64_t *b, int bbits) {
    bi_src x, y;
    int i;
    bi_open(&x, a, abits);
    bi_open(&y, b, bbits);
    if (x.fill != y.fill)
        return x.fill ? -1 : 1;
    for (i = (x.n > y.n ? x.n : y.n) - 1; i >= 0; i--) {
        uint64_t u = bi_get(&x, i), v = bi_get(&y, i);
        if (u != v)
            return u < v ? -1 : 1;
    }
    return 0;
}

static int bi_clz32(uint32_t x) {
    int n = 0;
    if (x < 0x10000u) { n += 16; x <<= 16; }
    if (x < 0x1000000u) { n += 8; x <<= 8; }
    if (x < 0x10000000u) { n += 4; x <<= 4; }
    if (x < 0x40000000u) { n += 2; x <<= 2; }
    return x < 0x80000000u ? n + 1 : n;
}

static int bi_clz64(uint64_t x) {
    return x >> 32 ? bi_clz32((uint32_t)(x >> 32)) : 32 + bi_clz32((uint32_t)x);
}

/* The magnitude of an operand as 32-bit digits; returns their number without
 * leading zeros. d has room for 2 * s->n digits. */
static int bi_magnitude(uint32_t *d, const bi_src *s) {
    uint64_t c = s->fill & 1;
    int i, n;
    for (i = 0; i < s->n; i++) {
        uint64_t v = bi_get(s, i);
        if (s->fill) {
            v = ~v + c;
            c = c && v == 0;
        }
        d[2 * i] = (uint32_t)v;
        d[2 * i + 1] = (uint32_t)(v >> 32);
    }
    for (n = 2 * s->n; n > 0 && d[n - 1] == 0; n--)
        ;
    return n;
}

/* The 32-bit digits of scratch space bi_divmod needs. */
#define BI_DIV_SCRATCH(abits, bbits) (4 * BI_LIMBS(abits) + 2 * BI_LIMBS(bbits) + 4)

/* Quotient and remainder, truncating toward zero; either result may be null.
 * The remainder has the sign of a. Dividing by zero (undefined in C) gives a
 * quotient of 0 and the remainder a. Schoolbook division in base 2^32
 * (Knuth, The Art of Computer Programming, volume 2, 4.3.1, algorithm D). */
static void bi_divmod(uint64_t *q, uint64_t *r, int rbits, int rn, const uint64_t *a, int abits,
                      const uint64_t *b, int bbits, uint32_t *scratch) {
    bi_src x, y;
    uint32_t *u, *v, *w;
    int un, vn, wn = 0, i, j, n = BI_LIMBS(rbits), qneg, rneg;
    bi_open(&x, a, abits);
    bi_open(&y, b, bbits);
    u = scratch;                    /* 2 * x.n + 1 digits */
    v = u + 2 * x.n + 2;            /* 2 * y.n */
    w = v + 2 * y.n;                /* 2 * x.n + 1 */
    un = bi_magnitude(u, &x);
    vn = bi_magnitude(v, &y);
    qneg = (x.fill != y.fill);
    rneg = x.fill != 0;

    if (vn == 0 || un < vn) {
        /* quotient 0, remainder a */
    } else if (un <= 2) {
        uint64_t m = u[0], d = v[0], t;
        if (un == 2)
            m |= (uint64_t)u[1] << 32;
        if (vn == 2)
            d |= (uint64_t)v[1] << 32;
        t = m / d;
        m -= t * d;
        w[0] = (uint32_t)t;
        w[1] = (uint32_t)(t >> 32);
        wn = 2;
        u[0] = (uint32_t)m;
        if (un == 2)
            u[1] = (uint32_t)(m >> 32);
    } else if (vn == 1) {
        uint64_t rem = 0;
        uint32_t d = v[0];
        for (i = un - 1; i >= 0; i--) {
            uint64_t t = rem << 32 | u[i];
            w[i] = (uint32_t)(t / d);
            rem = t - (uint64_t)w[i] * d;
            u[i] = 0;
        }
        u[0] = (uint32_t)rem;
        wn = un;
    } else {
        int s = bi_clz32(v[vn - 1]);
        uint64_t top, next;
        u[un] = 0;
        if (s) {
            for (i = vn - 1; i > 0; i--)
                v[i] = v[i] << s | v[i - 1] >> (32 - s);
            v[0] <<= s;
            for (i = un; i > 0; i--)
                u[i] = u[i] << s | u[i - 1] >> (32 - s);
            u[0] <<= s;
        }
        top = v[vn - 1];
        next = v[vn - 2];
        for (j = un - vn; j >= 0; j--) {
            uint64_t num = (uint64_t)u[j + vn] << 32 | u[j + vn - 1];
            uint64_t qd = num / top, rem = num - qd * top, c = 0;
            int64_t t;
            while (qd >> 32 || qd * next > (rem << 32 | u[j + vn - 2])) {
                qd--;
                rem += top;
                if (rem >> 32)
                    break;
            }
            for (i = 0; i < vn; i++) {
                uint64_t p = qd * v[i] + c;
                t = (int64_t)u[i + j] - (int64_t)(p & 0xffffffffu);
                u[i + j] = (uint32_t)t;
                c = (p >> 32) + (t < 0);
            }
            t = (int64_t)u[j + vn] - (int64_t)c;
            u[j + vn] = (uint32_t)t;
            if (t < 0) {            /* the estimate was one too large */
                qd--;
                c = 0;
                for (i = 0; i < vn; i++) {
                    c += (uint64_t)u[i + j] + v[i];
                    u[i + j] = (uint32_t)c;
                    c >>= 32;
                }
                u[j + vn] += (uint32_t)c;
            }
            w[j] = (uint32_t)qd;
        }
        wn = un - vn + 1;
        if (s)
            for (i = 0; i < vn; i++)
                u[i] = u[i] >> s | (i + 1 < un + 1 ? (uint32_t)((uint64_t)u[i + 1] << (32 - s)) : 0);
        for (i = vn; i < un; i++)
            u[i] = 0;
    }

    for (j = 0; j < 2; j++) {
        uint64_t *out = j ? r : q, c;
        uint32_t *d = j ? u : w;
        int dn = j ? un : wn, neg = j ? rneg : qneg;
        if (!out)
            continue;
        c = neg;
        for (i = 0; i < n; i++) {
            uint64_t t = 2 * i < dn ? d[2 * i] : 0;
            if (2 * i + 1 < dn)
                t |= (uint64_t)d[2 * i + 1] << 32;
            if (neg) {
                t = ~t + c;
                c = c && t == 0;
            }
            out[i] = t;
        }
        bi_close(out, rbits, rn);
    }
}

/* |a| rounded to `prec` (at most 113) significant bits, ties to even: an
 * integer m (m[1] the high limb) and an exponent e >= 0 with |a| ~ m * 2^e.
 * Returns the sign. m may come out as 2^prec. */
static int bi_round(const uint64_t *a, int abits, int prec, uint64_t m[2], int *exp) {
    bi_src x;
    int i, len, drop, neg, w, s, low;
    uint64_t c, sticky, half, v[3];
    bi_open(&x, a, abits);
    neg = x.fill != 0;
    *exp = 0;
    m[0] = m[1] = 0;
    /* Negating complements the limbs above the lowest nonzero one. */
    low = 0;
    while (low < x.n && bi_get(&x, low) == 0)
        low++;
    if (low == x.n)
        return 0;
#define BI_MAG(i) ((i) < low || (i) >= x.n ? 0 : !neg ? bi_get(&x, i) : (i) == low ? 0 - bi_get(&x, i) : ~bi_get(&x, i))
    for (i = x.n - 1; BI_MAG(i) == 0; i--)
        ;
    len = 64 * i + 64 - bi_clz64(BI_MAG(i));
    if (len <= prec) {
        m[0] = BI_MAG(0);
        m[1] = BI_MAG(1);
        return neg;
    }
    drop = len - prec;
    w = drop >> 6;
    s = drop & 63;
    for (i = 0; i < 3; i++)
        v[i] = BI_MAG(w + i);
    m[0] = s ? v[0] >> s | v[1] << (64 - s) : v[0];
    m[1] = s ? v[1] >> s | v[2] << (64 - s) : v[1];
    /* the dropped bits: the highest one, and whether any other is set */
    half = BI_MAG((drop - 1) >> 6) >> ((drop - 1) & 63) & 1;
    sticky = low < ((drop - 1) >> 6) ||
             (BI_MAG((drop - 1) >> 6) & (((uint64_t)1 << ((drop - 1) & 63)) - 1)) != 0;
#undef BI_MAG
    *exp = drop;
    c = half && (sticky || (m[0] & 1));
    m[0] += c;
    m[1] += c && m[0] == 0;
    return neg;
}

/* r = +-(m * 2^exp), truncated toward zero; exp may be negative. */
static void bi_from_parts(uint64_t *r, int rbits, int rn, uint64_t m0, uint64_t m1, int exp,
                          int neg) {
    int n = BI_LIMBS(rbits), i, w, s;
    uint64_t c = 1, p[3];
    if (exp < 0) {
        int k = -exp;
        if (k >= 128) {
            m0 = m1 = 0;
        } else if (k >= 64) {
            m0 = m1 >> (k - 64);
            m1 = 0;
        } else {
            m0 = m0 >> k | m1 << (64 - k);
            m1 >>= k;
        }
        exp = 0;
    }
    w = exp >> 6;
    s = exp & 63;
    p[0] = m0 << s;
    p[1] = s ? m1 << s | m0 >> (64 - s) : m1;
    p[2] = s ? m1 >> (64 - s) : 0;
    for (i = 0; i < n; i++) {
        uint64_t v = i >= w && i < w + 3 ? p[i - w] : 0;
        if (neg) {
            v = ~v + c;
            c = c && v == 0;
        }
        r[i] = v;
    }
    bi_close(r, rbits, rn);
}

#endif
