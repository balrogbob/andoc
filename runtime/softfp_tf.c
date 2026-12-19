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

typedef struct { uint64_t lo, hi; } u128;

/* Byte copy used for bit casts between long double/float/double and integers. */
static void copy_bytes(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    unsigned long i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
}

typedef struct {
    int sign;
    int64_t e;
    u128 S;
} fp_t;

enum { CL_ZERO, CL_FIN, CL_INF, CL_NAN };

#define M48 0x0000ffffffffffffULL
#define SIGN64 0x8000000000000000ULL

static u128 mk(uint64_t hi, uint64_t lo) {
    u128 r;
    r.hi = hi;
    r.lo = lo;
    return r;
}

/* ---- bit helpers ------------------------------------------------------- */

/* Number of leading zero bits of x; 64 for x == 0. */
static int clz64(uint64_t x) {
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

static int clz128(u128 x) {
    if (x.hi != 0)
        return clz64(x.hi);
    return 64 + clz64(x.lo);
}

/* 0 <= n < 128 */
static u128 shl128(u128 x, int n) {
    if (n == 0)
        return x;
    if (n >= 64)
        return mk(x.lo << (n - 64), 0);
    return mk((x.hi << n) | (x.lo >> (64 - n)), x.lo << n);
}

/* 0 <= n < 128 */
static u128 shr128(u128 x, int n) {
    if (n == 0)
        return x;
    if (n >= 64)
        return mk(0, x.hi >> (n - 64));
    return mk(x.hi >> n, (x.lo >> n) | (x.hi << (64 - n)));
}

/* Bit n of x, 0 <= n < 128. */
static int bit_at(u128 x, int n) {
    if (n >= 64)
        return (int)((x.hi >> (n - 64)) & 1);
    return (int)((x.lo >> n) & 1);
}

/* True if any of the low n bits of x is set. */
static int low_nonzero(u128 x, int n) {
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
static u128 shr_jam(u128 x, int n) {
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

static u128 add128(u128 a, u128 b, int *carry) {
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
static u128 sub128(u128 a, u128 b) {
    uint64_t lo = a.lo - b.lo;
    uint64_t borrow = a.lo < b.lo;
    return mk(a.hi - b.hi - borrow, lo);
}

static int cmp128(u128 a, u128 b) {
    if (a.hi != b.hi)
        return a.hi < b.hi ? -1 : 1;
    if (a.lo != b.lo)
        return a.lo < b.lo ? -1 : 1;
    return 0;
}

static u128 inc128(u128 a) {
    a.lo += 1;
    if (a.lo == 0)
        a.hi += 1;
    return a;
}

/* ---- binary128 classification, unpacking, rounding --------------------- */

static int classify(u128 a) {
    uint64_t e = (a.hi >> 48) & 0x7fff;
    int frac = ((a.hi & M48) | a.lo) != 0;
    if (e == 0x7fff)
        return frac ? CL_NAN : CL_INF;
    if (e == 0)
        return frac ? CL_FIN : CL_ZERO;
    return CL_FIN;
}

/* Sets the quiet bit of a NaN. */
static u128 quiet(u128 a) {
    a.hi |= 1ULL << 47;
    return a;
}

static u128 default_nan(void) {
    return mk(0x7fff800000000000ULL, 0);
}

/* Unpacks a finite nonzero binary128 value. */
static fp_t unpack_fin(u128 a) {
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

static u128 mag_inf(int prec, int emax) {
    return shl128(mk(0, (uint64_t)(2 * emax + 1)), prec - 1);
}

/*
 * Rounds (S / 2^127) * 2^e, S != 0 with its leading bit at 127 (sticky bits
 * may be ORed into the low bits), to a binary floating-point format with
 * `prec` significand bits, minimum normal exponent `emin` and maximum normal
 * exponent `emax`. Returns the magnitude of the encoding (no sign bit):
 * exponent field and fraction packed as in IEEE 754, infinity on overflow.
 */
static u128 round_pack(int64_t e, u128 S, int prec, int emin, int emax) {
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
static u128 pack_from_m(uint64_t m, int64_t q, int prec, int emin, int emax) {
    int p = 63 - clz64(m);
    return round_pack(p + q, shl128(mk(0, m), 127 - p), prec, emin, emax);
}

#define BIN128_PREC 113
#define BIN128_EMIN (-16382)
#define BIN128_EMAX 16383

static u128 with_sign(u128 mag, int sign) {
    if (sign)
        mag.hi |= SIGN64;
    return mag;
}

/* ---- arithmetic on bit patterns ---------------------------------------- */

static u128 tf_addsub(u128 a, u128 b, int negb) {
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
static void mul_wide(u128 a, u128 b, uint64_t r[8]) {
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

static u128 tf_mul(u128 a, u128 b) {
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

static u128 tf_div(u128 a, u128 b) {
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
static int tf_cmp_ordered(u128 a, u128 b) {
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

/*
 * Truncates |a| toward zero. *neg receives the sign, *big is set when the
 * magnitude is >= 2^64 or a is infinity or NaN (NaN saturates by its sign
 * bit, as libgcc does); zero and values below 1 give 0.
 */
static uint64_t tf_trunc_mag(u128 a, int *neg, int *big) {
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
