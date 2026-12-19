/*
 * AndoC runtime: IEEE 754 binary128 soft-float helpers for aarch64.
 *
 * On aarch64 `long double` is binary128 and the code generator calls these
 * helpers (GCC/compiler-rt ABI) for its arithmetic, comparisons and
 * conversions. This file is compiled by andoc itself, so it avoids __int128
 * and any gcc extension: all wide arithmetic is done on pairs of uint64_t.
 *
 * Conventions:
 *   - round to nearest, ties to even; subnormals, signed zeros, infinities
 *     handled; no exception flags.
 *   - NaN results are the quiet NaN of the first NaN operand (or the default
 *     quiet NaN 0x7fff800000000000 when none is an operand).
 *   - float<->binary128 and double<->binary128 conversions are exact in the
 *     widening direction; narrowing rounds.
 *   - fix*: truncation toward zero, saturating out-of-range values.
 *
 * Internal representation: u128 is {lo, hi} (lo first, matching the
 * little-endian memory layout of a binary128 value). A finite nonzero value
 * is unpacked to (sign, e, S): S is a 128-bit significand with its leading
 * bit at bit 127, and the value is (-1)^sign * S / 2^127 * 2^e.
 *
 * Only the whole file is guarded: where long double is not binary128 it
 * compiles to nothing. Only andoc's own headers are used (no libc headers).
 */
#include <stdint.h>

/* Compiled only where long double is IEEE binary128 (aarch64 Linux and
 * Android, and x86_64 Android); glibc x86_64 long double is x87 and needs no
 * helpers. */
#if defined(__LDBL_MANT_DIG__) && __LDBL_MANT_DIG__ == 113

#include "../src/softfp128.h"

static void copy_bytes(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    unsigned long i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
}

/* ---- conversion helpers ------------------------------------------------ */

static long double to_ld(u128 b) {
    long double x;
    copy_bytes(&x, &b, 16);
    return x;
}

static u128 from_ld(long double x) {
    u128 b;
    copy_bytes(&b, &x, 16);
    return b;
}

/* ---- arithmetic exports ------------------------------------------------ */

long double __addtf3(long double a, long double b) {
    return to_ld(tf_addsub(from_ld(a), from_ld(b), 0));
}

long double __subtf3(long double a, long double b) {
    return to_ld(tf_addsub(from_ld(a), from_ld(b), 1));
}

long double __multf3(long double a, long double b) {
    return to_ld(tf_mul(from_ld(a), from_ld(b)));
}

long double __divtf3(long double a, long double b) {
    return to_ld(tf_div(from_ld(a), from_ld(b)));
}

long double __negtf2(long double a) {
    u128 b = from_ld(a);
    b.hi ^= SIGN64;
    return to_ld(b);
}

/* ---- comparisons (libgcc return conventions) --------------------------- */

/* eq/ne: 0 iff equal; nonzero when unordered. */
int __eqtf2(long double a, long double b) {
    u128 x = from_ld(a);
    u128 y = from_ld(b);
    if (classify(x) == CL_NAN || classify(y) == CL_NAN)
        return 1;
    return tf_cmp_ordered(x, y);
}

int __netf2(long double a, long double b) {
    return __eqtf2(a, b);
}

/* lt/le: <0 / <=0 when true; 1 when unordered. */
int __lttf2(long double a, long double b) {
    u128 x = from_ld(a);
    u128 y = from_ld(b);
    if (classify(x) == CL_NAN || classify(y) == CL_NAN)
        return 1;
    return tf_cmp_ordered(x, y);
}

int __letf2(long double a, long double b) {
    return __lttf2(a, b);
}

/* gt/ge: >0 / >=0 when true; -1 when unordered. */
int __gttf2(long double a, long double b) {
    u128 x = from_ld(a);
    u128 y = from_ld(b);
    if (classify(x) == CL_NAN || classify(y) == CL_NAN)
        return -1;
    return tf_cmp_ordered(x, y);
}

int __getf2(long double a, long double b) {
    return __gttf2(a, b);
}

int __unordtf2(long double a, long double b) {
    return classify(from_ld(a)) == CL_NAN || classify(from_ld(b)) == CL_NAN;
}

/* ---- conversions to and from float / double ---------------------------- */

long double __extendsftf2(float a) {
    uint32_t bits;
    uint64_t sign;
    uint32_t E;
    uint64_t frac;
    u128 r;
    copy_bytes(&bits, &a, 4);
    sign = bits >> 31;
    E = (bits >> 23) & 0xff;
    frac = bits & 0x7fffff;
    if (E == 0xff) {
        /* 23-bit payload moves to the top of the 112-bit fraction */
        r = frac != 0 ? quiet(mk(frac << 25, 0)) : mk(0, 0);
        r.hi |= (0x7fffULL << 48) | (sign << 63);
        return to_ld(r);
    }
    if (E == 0 && frac == 0)
        return to_ld(mk(sign << 63, 0));
    if (E == 0)
        r = pack_from_m(frac, -149, BIN128_PREC, BIN128_EMIN, BIN128_EMAX);
    else
        r = pack_from_m(frac | (1ULL << 23), (int64_t)E - 150, BIN128_PREC, BIN128_EMIN, BIN128_EMAX);
    return to_ld(with_sign(r, (int)sign));
}

long double __extenddftf2(double a) {
    uint64_t bits;
    uint64_t sign;
    uint64_t E;
    uint64_t frac;
    u128 r;
    copy_bytes(&bits, &a, 8);
    sign = bits >> 63;
    E = (bits >> 52) & 0x7ff;
    frac = bits & 0xfffffffffffffULL;
    if (E == 0x7ff) {
        r = mk(0x7fffULL << 48, 0);
        if (frac != 0) {
            /* 52-bit payload moves to the top of the 112-bit fraction */
            r = quiet(mk((frac >> 4), frac << 60));
            r.hi |= 0x7fffULL << 48;
        }
        r.hi |= sign << 63;
        return to_ld(r);
    }
    if (E == 0 && frac == 0)
        return to_ld(mk(sign << 63, 0));
    if (E == 0)
        r = pack_from_m(frac, -1074, BIN128_PREC, BIN128_EMIN, BIN128_EMAX);
    else
        r = pack_from_m(frac | (1ULL << 52), (int64_t)E - 1075, BIN128_PREC, BIN128_EMIN, BIN128_EMAX);
    return to_ld(with_sign(r, (int)sign));
}

float __trunctfsf2(long double a) {
    u128 b = from_ld(a);
    int c = classify(b);
    uint32_t sign = (uint32_t)(b.hi >> 63);
    uint32_t bits;
    float f;
    if (c == CL_NAN) {
        bits = (sign << 31) | 0x7f800000u | 0x00400000u | (uint32_t)((b.hi & M48) >> 25);
    } else if (c == CL_INF) {
        bits = (sign << 31) | 0x7f800000u;
    } else if (c == CL_ZERO) {
        bits = sign << 31;
    } else {
        fp_t x = unpack_fin(b);
        u128 m = round_pack(x.e, x.S, 24, -126, 127);
        bits = (sign << 31) | (uint32_t)m.lo;
    }
    copy_bytes(&f, &bits, 4);
    return f;
}

double __trunctfdf2(long double a) {
    u128 b = from_ld(a);
    int c = classify(b);
    uint64_t sign = b.hi >> 63;
    uint64_t bits;
    double d;
    if (c == CL_NAN) {
        /* top 52 bits of the 112-bit fraction */
        uint64_t payload = ((b.hi & M48) << 4) | (b.lo >> 60);
        bits = (sign << 63) | (0x7ffULL << 52) | (1ULL << 51) | payload;
    } else if (c == CL_INF) {
        bits = (sign << 63) | (0x7ffULL << 52);
    } else if (c == CL_ZERO) {
        bits = sign << 63;
    } else {
        fp_t x = unpack_fin(b);
        u128 m = round_pack(x.e, x.S, 53, -1022, 1023);
        bits = (sign << 63) | m.lo;
    }
    copy_bytes(&d, &bits, 8);
    return d;
}

/* ---- integer to binary128 ---------------------------------------------- */

long double __floatsitf(int a) {
    uint64_t m = a < 0 ? (uint64_t)(-(int64_t)a) : (uint64_t)a;
    if (m == 0)
        return to_ld(mk(0, 0));
    return to_ld(with_sign(pack_from_m(m, 0, BIN128_PREC, BIN128_EMIN, BIN128_EMAX), a < 0));
}

long double __floatunsitf(unsigned int a) {
    if (a == 0)
        return to_ld(mk(0, 0));
    return to_ld(pack_from_m((uint64_t)a, 0, BIN128_PREC, BIN128_EMIN, BIN128_EMAX));
}

long double __floatditf(int64_t a) {
    uint64_t m = a < 0 ? 0 - (uint64_t)a : (uint64_t)a;
    if (m == 0)
        return to_ld(mk(0, 0));
    return to_ld(with_sign(pack_from_m(m, 0, BIN128_PREC, BIN128_EMIN, BIN128_EMAX), a < 0));
}

long double __floatunditf(uint64_t a) {
    if (a == 0)
        return to_ld(mk(0, 0));
    return to_ld(pack_from_m(a, 0, BIN128_PREC, BIN128_EMIN, BIN128_EMAX));
}

/* ---- binary128 to integer (truncate, saturate) ------------------------- */

int __fixtfsi(long double a) {
    int neg;
    int big;
    uint64_t m = tf_trunc_mag(from_ld(a), &neg, &big);
    if (neg) {
        if (big || m > 0x80000000ULL)
            return (int)0x80000000u;
        return (int)(-(int64_t)m);
    }
    if (big || m > 0x7fffffffULL)
        return 0x7fffffff;
    return (int)m;
}

unsigned int __fixunstfsi(long double a) {
    int neg;
    int big;
    uint64_t m = tf_trunc_mag(from_ld(a), &neg, &big);
    if (neg)
        return 0;
    if (big || m > 0xffffffffULL)
        return 0xffffffffu;
    return (unsigned int)m;
}

int64_t __fixtfdi(long double a) {
    int neg;
    int big;
    uint64_t m = tf_trunc_mag(from_ld(a), &neg, &big);
    if (neg) {
        if (big || m > SIGN64)
            return (int64_t)SIGN64;
        return (int64_t)(0 - m);
    }
    if (big || m > 0x7fffffffffffffffULL)
        return 0x7fffffffffffffffLL;
    return (int64_t)m;
}

uint64_t __fixunstfdi(long double a) {
    int neg;
    int big;
    uint64_t m = tf_trunc_mag(from_ld(a), &neg, &big);
    if (neg)
        return 0;
    if (big)
        return 0xffffffffffffffffULL;
    return m;
}

#endif /* binary128 long double */
