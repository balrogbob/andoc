/* softfp128.h - IEEE 754 binary128 arithmetic on bit patterns.
 *
 * Shared by the aarch64 soft-float runtime (runtime/softfp_tf.c, which wraps
 * these in the libgcc ABI) and the compiler, whose constant folder must round
 * long double constants exactly as the target does. Compiled by andoc itself or
 * by the host compiler: only stdint.h, no __int128, no gcc extension.
 *
 * Conventions: round to nearest, ties to even; u128 is {lo, hi}, lo first, the
 * little-endian layout of a binary128 value. See softfp_tf.c for details.
 */
#ifndef ANDOC_SOFTFP128_H
#define ANDOC_SOFTFP128_H

#include <stdint.h>

typedef struct { uint64_t lo, hi; } u128;

typedef struct {
    int sign;
    int64_t e;
    u128 S;
} fp_t;

enum { CL_ZERO, CL_FIN, CL_INF, CL_NAN };

#define M48 0x0000ffffffffffffULL
#define SIGN64 0x8000000000000000ULL

static inline u128 mk(uint64_t hi, uint64_t lo) {
    u128 r;
    r.hi = hi;
    r.lo = lo;
    return r;
}

/* ---- bit helpers ------------------------------------------------------- */

/* Number of leading zero bits of x; 64 for x == 0. */
static inline int clz64(uint64_t x) {
    int n = 0;
    if (x == 0)
        return 64;
    if ((x >> 32) == 0) { n += 32; x <<= 32; }
    if ((x >> 48) == 0) { n += 16; x <<= 16; }
    if ((x >> 56) == 0) { n += 8; x <<= 8; }
    if ((x >> 60) == 0) { n += 4; x <<= 4; }
    if ((x >> 62) == 0) { n += 2; x <<= 2; }
    if ((x >> 63) == 0) { n += 1; }
    return n;
}

static inline int clz128(u128 x) {
    if (x.hi != 0)
        return clz64(x.hi);
    return 64 + clz64(x.lo);
}

/* 0 <= n < 128 */
static inline u128 shl128(u128 x, int n) {
    if (n == 0)
        return x;
    if (n >= 64)
        return mk(x.lo << (n - 64), 0);
    return mk((x.hi << n) | (x.lo >> (64 - n)), x.lo << n);
}

/* 0 <= n < 128 */
static inline u128 shr128(u128 x, int n) {
    if (n == 0)
        return x;
    if (n >= 64)
        return mk(0, x.hi >> (n - 64));
    return mk(x.hi >> n, (x.lo >> n) | (x.hi << (64 - n)));
}

/* Bit n of x, 0 <= n < 128. */
static inline int bit_at(u128 x, int n) {
    if (n >= 64)
        return (int)((x.hi >> (n - 64)) & 1);
    return (int)((x.lo >> n) & 1);
}

/* True if any of the low n bits of x is set. */
static inline int low_nonzero(u128 x, int n) {
    if (n <= 0)
        return 0;
    if (n >= 128)
        return (x.hi | x.lo) != 0;
    if (n < 64)
        return (x.lo & ((1ULL << n) - 1)) != 0;
    if (n == 64)
        return x.lo != 0;
    return x.lo != 0 || (x.hi & ((1ULL << (n - 64)) - 1)) != 0;
}

/* Logical right shift that ORs every shifted-out bit into bit 0. */
static inline u128 shr_jam(u128 x, int n) {
    u128 r;
    if (n <= 0)
        return x;
    if (n >= 128)
        return mk(0, (x.hi | x.lo) != 0);
    r = shr128(x, n);
    if (low_nonzero(x, n))
        r.lo |= 1;
    return r;
}

static inline u128 add128(u128 a, u128 b, int *carry) {
    uint64_t lo = a.lo + b.lo;
    uint64_t c1 = lo < a.lo;
    uint64_t hs = a.hi + b.hi;
    uint64_t c2 = hs < a.hi;
    uint64_t hr = hs + c1;
    uint64_t c3 = hr < hs;
    if (carry)
        *carry = (int)(c2 | c3);
    return mk(hr, lo);
}

/* a - b modulo 2^128 */
static inline u128 sub128(u128 a, u128 b) {
    uint64_t lo = a.lo - b.lo;
    uint64_t borrow = a.lo < b.lo;
    return mk(a.hi - b.hi - borrow, lo);
}

static inline int cmp128(u128 a, u128 b) {
    if (a.hi != b.hi)
        return a.hi < b.hi ? -1 : 1;
    if (a.lo != b.lo)
        return a.lo < b.lo ? -1 : 1;
    return 0;
}

static inline u128 inc128(u128 a) {
    a.lo += 1;
    if (a.lo == 0)
        a.hi += 1;
    return a;
}

/* ---- binary128 classification, unpacking, rounding --------------------- */

static inline int classify(u128 a) {
    uint64_t e = (a.hi >> 48) & 0x7fff;
    int frac = ((a.hi & M48) | a.lo) != 0;
    if (e == 0x7fff)
        return frac ? CL_NAN : CL_INF;
    if (e == 0)
        return frac ? CL_FIN : CL_ZERO;
    return CL_FIN;
}

/* Sets the quiet bit of a NaN. */
static inline u128 quiet(u128 a) {
    a.hi |= 1ULL << 47;
    return a;
}

static inline u128 default_nan(void) {
    return mk(0x7fff800000000000ULL, 0);
}

/* Unpacks a finite nonzero binary128 value. */
static inline fp_t unpack_fin(u128 a) {
    fp_t r;
    uint64_t E = (a.hi >> 48) & 0x7fff;
    uint64_t fh = a.hi & M48;
    r.sign = (int)(a.hi >> 63);
    if (E != 0) {
        uint64_t sig_hi = (1ULL << 48) | fh;
        r.S = mk((sig_hi << 15) | (a.lo >> 49), a.lo << 15);
        r.e = (int64_t)E - 16383;
    } else {
        /* subnormal: value = F * 2^-16494 with F = fh:lo (112 bits) */
        int p = fh ? 64 + (63 - clz64(fh)) : 63 - clz64(a.lo);
        r.S = shl128(mk(fh, a.lo), 127 - p);
        r.e = (int64_t)p - 16494;
    }
    return r;
}

static inline u128 mag_inf(int prec, int emax) {
    return shl128(mk(0, (uint64_t)(2 * emax + 1)), prec - 1);
}

/*
 * Rounds (S / 2^127) * 2^e, S != 0 with its leading bit at 127 (sticky bits
 * may be ORed into the low bits), to a binary floating-point format with
 * `prec` significand bits, minimum normal exponent `emin` and maximum normal
 * exponent `emax`. Returns the magnitude of the encoding (no sign bit):
 * exponent field and fraction packed as in IEEE 754, infinity on overflow.
 */
static inline u128 round_pack(int64_t e, u128 S, int prec, int emin, int emax) {
    int pshift = 128 - prec;
    int sub = e < emin;
    int guard;
    int sticky;
    u128 kept;
    u128 packed;

    if (e > emax)
        return mag_inf(prec, emax);
    if (sub) {
        int64_t k = (int64_t)emin - e;
        S = shr_jam(S, k > 200 ? 200 : (int)k);
    }
    guard = bit_at(S, pshift - 1);
    sticky = low_nonzero(S, pshift - 1);
    kept = shr128(S, pshift);
    if (guard && (sticky || (kept.lo & 1)))
        kept = inc128(kept);
    if (sub) {
        packed = kept;
    } else {
        u128 base = shl128(mk(0, (uint64_t)(e + emax - 1)), prec - 1);
        packed = add128(base, kept, 0);
    }
    if (cmp128(packed, mag_inf(prec, emax)) >= 0)
        packed = mag_inf(prec, emax);
    return packed;
}

/* Magnitude encoding of m * 2^q (m != 0), exact or rounded. */
static inline u128 pack_from_m(uint64_t m, int64_t q, int prec, int emin, int emax) {
    int p = 63 - clz64(m);
    return round_pack(p + q, shl128(mk(0, m), 127 - p), prec, emin, emax);
}

#define BIN128_PREC 113
#define BIN128_EMIN (-16382)
#define BIN128_EMAX 16383

static inline u128 with_sign(u128 mag, int sign) {
    if (sign)
        mag.hi |= SIGN64;
    return mag;
}

/* ---- arithmetic on bit patterns ---------------------------------------- */

static inline u128 tf_addsub(u128 a, u128 b, int negb) {
    int sa = (int)(a.hi >> 63);
    int sb = (int)(b.hi >> 63) ^ negb;
    int ca = classify(a);
    int cb = classify(b);
    fp_t x, y;
    u128 ys, S;
    int carry;
    int sign;
    int64_t e;

    if (ca == CL_NAN)
        return quiet(a);
    if (cb == CL_NAN)
        return quiet(b);
    if (ca == CL_INF && cb == CL_INF) {
        if (sa != sb)
            return default_nan();
        return mk(((uint64_t)sa << 63) | (0x7fffULL << 48), 0);
    }
    if (ca == CL_INF)
        return mk(((uint64_t)sa << 63) | (0x7fffULL << 48), 0);
    if (cb == CL_INF)
        return mk(((uint64_t)sb << 63) | (0x7fffULL << 48), 0);
    if (ca == CL_ZERO && cb == CL_ZERO)
        return mk((uint64_t)(sa & sb) << 63, 0);
    if (ca == CL_ZERO)
        return mk((b.hi & ~SIGN64) | ((uint64_t)sb << 63), b.lo);
    if (cb == CL_ZERO)
        return a;

    x = unpack_fin(a);
    y = unpack_fin(b);
    x.sign = sa;
    y.sign = sb;
    if (y.e > x.e) {
        fp_t t = x;
        x = y;
        y = t;
    }
    ys = shr_jam(y.S, (int)((x.e - y.e) > 200 ? 200 : (x.e - y.e)));

    if (x.sign == y.sign) {
        u128 s = add128(x.S, ys, &carry);
        if (carry) {
            /* sum has one bit more than 128: shift right, keeping the lost bit */
            S = mk(SIGN64 | (s.hi >> 1), (s.hi << 63) | (s.lo >> 1) | (s.lo & 1));
            e = x.e + 1;
        } else {
            S = s;
            e = x.e;
        }
        sign = x.sign;
    } else {
        int swap = cmp128(x.S, ys) < 0;
        u128 D;
        int lz;
        if (swap) {
            D = sub128(ys, x.S);
            sign = y.sign;
        } else {
            D = sub128(x.S, ys);
            sign = x.sign;
        }
        if (D.hi == 0 && D.lo == 0)
            return mk(0, 0);
        lz = clz128(D);
        S = shl128(D, lz);
        e = x.e - lz;
    }
    return with_sign(round_pack(e, S, BIN128_PREC, BIN128_EMIN, BIN128_EMAX), sign);
}

/* 128 x 128 -> 256-bit product in eight 32-bit limbs r[0..7]. */
static inline void mul_wide(u128 a, u128 b, uint64_t r[8]) {
    uint64_t al[4];
    uint64_t bl[4];
    int i;
    int j;
    al[0] = a.lo & 0xffffffffULL;
    al[1] = a.lo >> 32;
    al[2] = a.hi & 0xffffffffULL;
    al[3] = a.hi >> 32;
    bl[0] = b.lo & 0xffffffffULL;
    bl[1] = b.lo >> 32;
    bl[2] = b.hi & 0xffffffffULL;
    bl[3] = b.hi >> 32;
    for (i = 0; i < 8; i++)
        r[i] = 0;
    for (i = 0; i < 4; i++) {
        uint64_t carry = 0;
        for (j = 0; j < 4; j++) {
            uint64_t t = r[i + j] + al[i] * bl[j] + carry;
            r[i + j] = t & 0xffffffffULL;
            carry = t >> 32;
        }
        r[i + 4] = carry;
    }
}

static inline u128 tf_mul(u128 a, u128 b) {
    int sign = (int)((a.hi ^ b.hi) >> 63);
    int ca = classify(a);
    int cb = classify(b);
    fp_t x;
    fp_t y;
    uint64_t r[8];
    int top;
    int64_t e;
    u128 S;
    int sticky;

    if (ca == CL_NAN)
        return quiet(a);
    if (cb == CL_NAN)
        return quiet(b);
    if (ca == CL_INF || cb == CL_INF) {
        if (ca == CL_ZERO || cb == CL_ZERO)
            return default_nan();
        return mk((uint64_t)sign << 63 | (0x7fffULL << 48), 0);
    }
    if (ca == CL_ZERO || cb == CL_ZERO)
        return mk((uint64_t)sign << 63, 0);

    x = unpack_fin(a);
    y = unpack_fin(b);
    mul_wide(x.S, y.S, r);
    top = (int)((r[7] >> 31) & 1);
    if (!top) {
        /* product in [2^254, 2^255): shift left one bit */
        int i;
        for (i = 7; i >= 1; i--)
            r[i] = ((r[i] << 1) | (r[i - 1] >> 31)) & 0xffffffffULL;
        r[0] = (r[0] << 1) & 0xffffffffULL;
    }
    e = x.e + y.e + top;
    S = mk((r[7] << 32) | r[6], (r[5] << 32) | r[4]);
    sticky = (r[3] | r[2] | r[1] | r[0]) != 0;
    if (sticky)
        S.lo |= 1;
    return with_sign(round_pack(e, S, BIN128_PREC, BIN128_EMIN, BIN128_EMAX), sign);
}

static inline u128 tf_div(u128 a, u128 b) {
    int sign = (int)((a.hi ^ b.hi) >> 63);
    int ca = classify(a);
    int cb = classify(b);
    fp_t x;
    fp_t y;
    u128 r;
    u128 q;
    int ge0;
    int i;
    int64_t e;
    u128 S;

    if (ca == CL_NAN)
        return quiet(a);
    if (cb == CL_NAN)
        return quiet(b);
    if (ca == CL_INF) {
        if (cb == CL_INF)
            return default_nan();
        return mk((uint64_t)sign << 63 | (0x7fffULL << 48), 0);
    }
    if (cb == CL_INF)
        return mk((uint64_t)sign << 63, 0);
    if (cb == CL_ZERO) {
        if (ca == CL_ZERO)
            return default_nan();
        return mk((uint64_t)sign << 63 | (0x7fffULL << 48), 0);
    }
    if (ca == CL_ZERO)
        return mk((uint64_t)sign << 63, 0);

    x = unpack_fin(a);
    y = unpack_fin(b);
    /* Long division: q = floor(A * 2^127 / B), with 128 quotient bits. */
    r = x.S;
    ge0 = cmp128(r, y.S) >= 0;
    q = mk(0, ge0);
    if (ge0)
        r = sub128(r, y.S);
    for (i = 0; i < 127; i++) {
        int carry = (int)(r.hi >> 63);
        int ge;
        r = shl128(r, 1);
        ge = carry || cmp128(r, y.S) >= 0;
        if (ge)
            r = sub128(r, y.S);
        q = shl128(q, 1);
        q.lo |= (uint64_t)ge;
    }
    e = x.e - y.e;
    if (ge0) {
        S = q;
    } else {
        S = shl128(q, 1);
        e -= 1;
    }
    if (r.hi != 0 || r.lo != 0)
        S.lo |= 1;
    return with_sign(round_pack(e, S, BIN128_PREC, BIN128_EMIN, BIN128_EMAX), sign);
}

/* Three-way compare of two ordered (non-NaN) values: -1, 0, 1. */
static inline int tf_cmp_ordered(u128 a, u128 b) {
    int sa = (int)(a.hi >> 63);
    int sb = (int)(b.hi >> 63);
    int ca = classify(a) == CL_ZERO;
    int cb = classify(b) == CL_ZERO;
    int c;
    u128 ma = mk(a.hi & ~SIGN64, a.lo);
    u128 mb = mk(b.hi & ~SIGN64, b.lo);
    if (ca && cb)
        return 0;
    if (sa != sb)
        return sa ? -1 : 1;
    c = cmp128(ma, mb);
    return sa ? -c : c;
}

/*
 * Truncates |a| toward zero. *neg receives the sign, *big is set when the
 * magnitude is >= 2^64 or a is infinity or NaN (NaN saturates by its sign
 * bit, as libgcc does); zero and values below 1 give 0.
 */
static inline uint64_t tf_trunc_mag(u128 a, int *neg, int *big) {
    int c = classify(a);
    fp_t x;
    *neg = (int)(a.hi >> 63);
    *big = 0;
    if (c == CL_ZERO)
        return 0;
    if (c == CL_INF || c == CL_NAN) {
        *big = 1;
        return 0;
    }
    x = unpack_fin(a);
    if (x.e < 0)
        return 0;
    if (x.e >= 64) {
        *big = 1;
        return 0;
    }
    return x.S.hi >> (63 - x.e);
}

#endif /* ANDOC_SOFTFP128_H */
