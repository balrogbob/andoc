/*
 * AndoC runtime: 128-bit integer helpers with the libgcc names and ABI used
 * for __int128 (__multi3, __divti3, __floattidf, __fixdfti, ...).
 *
 * The backends call these for the operations that have no single machine
 * instruction. This file is compiled by andoc itself, so it avoids __int128
 * and every gcc extension: all wide values are a pair of uint64_t.
 *
 * ABI: a 128-bit integer is passed and returned as u128 {lo, hi}, little
 * endian (lo is the first 8 bytes in memory). A 16-byte struct of two
 * INTEGER-class halves is passed in two integer registers and returned in
 * two, exactly like __int128: rdi:rsi / rax:rdx on x86_64 SysV, and x0:x1 /
 * x2:x3 on AAPCS64 (the struct has alignment 8 where __int128 has 16, but
 * every helper takes its 128-bit arguments first, so the register pair is
 * the same). Shift counts are plain int, passed after the 128-bit value.
 *
 * Division by zero and out-of-range conversions have no defined result here
 * (libgcc's are unspecified too); the quotient is 0 for a zero divisor.
 */
#include <stdint.h>

typedef struct { uint64_t lo, hi; } u128;

#ifdef __ANDOC_WINDOWS__   /* both Windows targets; -posix does not define _WIN64 */
/* Microsoft x64: libgcc passes a 128-bit integer by pointer to a copy (as
 * it does this 16-byte struct) but returns it in XMM0, where this struct
 * would come back through a hidden pointer. The helpers that return one are
 * compiled under internal names and given __int128 wrappers at the end. */
#define __udivti3 __andoc_udivti3
#define __umodti3 __andoc_umodti3
#define __udivmodti4 __andoc_udivmodti4
#define __divti3 __andoc_divti3
#define __modti3 __andoc_modti3
#define __multi3 __andoc_multi3
#define __ashlti3 __andoc_ashlti3
#define __lshrti3 __andoc_lshrti3
#define __ashrti3 __andoc_ashrti3
#define __fixdfti __andoc_fixdfti
#define __fixunsdfti __andoc_fixunsdfti
#define __fixsfti __andoc_fixsfti
#define __fixunssfti __andoc_fixunssfti
#endif

static void copy_bytes(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    unsigned long i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
}

#define SIGN64 0x8000000000000000ULL

static u128 mk128(uint64_t hi, uint64_t lo) {
    u128 r;
    r.hi = hi;
    r.lo = lo;
    return r;
}

static u128 zero128(void) {
    return mk128(0, 0);
}

static int is_zero128(u128 a) {
    return (a.lo | a.hi) == 0;
}

/* Unsigned a < b. */
static int ult128(u128 a, u128 b) {
    return a.hi < b.hi || (a.hi == b.hi && a.lo < b.lo);
}

static u128 sub128(u128 a, u128 b) {
    u128 r;
    r.lo = a.lo - b.lo;
    r.hi = a.hi - b.hi - (a.lo < b.lo);
    return r;
}

/* Two's complement negation (wraps for the most negative value). */
static u128 neg128(u128 a) {
    return sub128(zero128(), a);
}

/* Bit i of a, 0 <= i < 128. */
static uint64_t bit128(u128 a, unsigned i) {
    return i < 64 ? (a.lo >> i) & 1 : (a.hi >> (i - 64)) & 1;
}

/* True if any bit below position i (0 <= i <= 127) is set. */
static int anylow128(u128 a, unsigned i) {
    if (i == 0)
        return 0;
    if (i <= 64) {
        uint64_t mask = i == 64 ? ~0ULL : ((1ULL << i) - 1);
        return (a.lo & mask) != 0;
    }
    return a.lo != 0 || (a.hi & ((1ULL << (i - 64)) - 1)) != 0;
}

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

/* Number of significant bits of a (0 for zero). */
static int bitlen128(u128 a) {
    if (a.hi != 0)
        return 128 - clz64(a.hi);
    return 64 - clz64(a.lo);
}

/* ---- multiplication ----------------------------------------------------- */

/* Full 128-bit product of two 64-bit values, via 32-bit halves. */
static u128 mul64x64(uint64_t x, uint64_t y) {
    uint64_t m32 = 0xffffffffULL;
    uint64_t x0 = x & m32, x1 = x >> 32;
    uint64_t y0 = y & m32, y1 = y >> 32;
    uint64_t p00 = x0 * y0, p01 = x0 * y1, p10 = x1 * y0, p11 = x1 * y1;
    uint64_t mid = (p00 >> 32) + (p01 & m32) + (p10 & m32);
    return mk128(p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32),
                 (mid << 32) | (p00 & m32));
}

/* Low 128 bits of a*b. */
static u128 mul128(u128 a, u128 b) {
    u128 r = mul64x64(a.lo, b.lo);
    r.hi += a.lo * b.hi + a.hi * b.lo;
    return r;
}

/* ---- shifts ------------------------------------------------------------- */

/* Logical or arithmetic shifts by n in [0, 127]. */
static u128 shl128(u128 a, unsigned n) {
    if (n == 0)
        return a;
    if (n >= 64)
        return mk128(a.lo << (n - 64), 0);
    return mk128((a.hi << n) | (a.lo >> (64 - n)), a.lo << n);
}

static u128 lshr128(u128 a, unsigned n) {
    if (n == 0)
        return a;
    if (n >= 64)
        return mk128(0, a.hi >> (n - 64));
    return mk128(a.hi >> n, (a.lo >> n) | (a.hi << (64 - n)));
}

/* x >> s with the sign bit (all ones in fill) shifted in; s in [0, 63]. */
static uint64_t sar64(uint64_t x, uint64_t fill, unsigned s) {
    return (x >> s) | (fill & ~(UINT64_MAX >> s));
}

static u128 ashr128(u128 a, unsigned n) {
    uint64_t fill = (a.hi & SIGN64) ? UINT64_MAX : 0;
    if (n == 0)
        return a;
    if (n >= 64)
        return mk128(fill, sar64(a.hi, fill, n - 64));
    return mk128(sar64(a.hi, fill, n), (a.lo >> n) | (a.hi << (64 - n)));
}

/* ---- division ----------------------------------------------------------- */

/* Unsigned n / d; the remainder goes to *rem when rem is not null.
 * A zero divisor gives quotient 0 and remainder 0. */
static u128 udivmod128(u128 n, u128 d, u128 *rem) {
    u128 q, r;
    int i;

    if (is_zero128(d)) {
        if (rem)
            *rem = zero128();
        return zero128();
    }
    if (n.hi == 0 && d.hi == 0) {
        q = mk128(0, n.lo / d.lo);
        if (rem)
            *rem = mk128(0, n.lo % d.lo);
        return q;
    }
    if (ult128(n, d)) {
        if (rem)
            *rem = n;
        return zero128();
    }

    /* Shift-subtract, most significant bit first. The remainder can need
     * 129 bits before the subtraction, so the carry out of its top bit is
     * kept separately. */
    q = zero128();
    r = zero128();
    for (i = 127; i >= 0; i--) {
        uint64_t carry = r.hi >> 63;
        r = shl128(r, 1);
        r.lo |= bit128(n, (unsigned)i);
        if (carry || !ult128(r, d)) {
            r = sub128(r, d);
            if (i < 64)
                q.lo |= 1ULL << i;
            else
                q.hi |= 1ULL << (i - 64);
        }
    }
    if (rem)
        *rem = r;
    return q;
}

u128 __udivti3(u128 a, u128 b) {
    return udivmod128(a, b, 0);
}

u128 __umodti3(u128 a, u128 b) {
    u128 r;
    udivmod128(a, b, &r);
    return r;
}

u128 __udivmodti4(u128 a, u128 b, u128 *rem) {
    return udivmod128(a, b, rem);
}

/* Signed division truncates toward zero; the remainder takes the sign of
 * the dividend. */
u128 __divti3(u128 a, u128 b) {
    int sa = (a.hi & SIGN64) != 0, sb = (b.hi & SIGN64) != 0;
    u128 q = udivmod128(sa ? neg128(a) : a, sb ? neg128(b) : b, 0);
    return (sa != sb) ? neg128(q) : q;
}

u128 __modti3(u128 a, u128 b) {
    int sa = (a.hi & SIGN64) != 0, sb = (b.hi & SIGN64) != 0;
    u128 r;
    udivmod128(sa ? neg128(a) : a, sb ? neg128(b) : b, &r);
    return sa ? neg128(r) : r;
}

u128 __multi3(u128 a, u128 b) {
    return mul128(a, b);
}

/* ---- shift helpers ------------------------------------------------------ */

/* Counts outside [0, 127] shift everything out (sign fill for ashr). */
u128 __ashlti3(u128 a, int b) {
    if (b < 0 || b > 127)
        return zero128();
    return shl128(a, (unsigned)b);
}

u128 __lshrti3(u128 a, int b) {
    if (b < 0 || b > 127)
        return zero128();
    return lshr128(a, (unsigned)b);
}

u128 __ashrti3(u128 a, int b) {
    if (b < 0 || b > 127)
        return mk128((a.hi & SIGN64) ? UINT64_MAX : 0,
                     (a.hi & SIGN64) ? UINT64_MAX : 0);
    return ashr128(a, (unsigned)b);
}

/* ---- integer to floating point ----------------------------------------- */

/* Round the nonzero unsigned value u to P significant bits (P <= 64),
 * ties to even. On return *m holds P bits with the top one set and *e is the
 * binary exponent of the leading bit: u ~= m * 2^(e - P + 1). */
static void round_sig(u128 u, int P, uint64_t *m, int *e) {
    int n = bitlen128(u);
    int shift, i;
    uint64_t top;
    int half, sticky;

    if (n <= P) {
        *m = u.lo << (P - n);
        *e = n - 1;
        return;
    }
    shift = n - P;
    top = lshr128(u, (unsigned)shift).lo;
    half = (int)bit128(u, (unsigned)(shift - 1));
    sticky = anylow128(u, (unsigned)(shift - 1));
    if (half && (sticky || (top & 1)))
        top++;
    i = n - 1;
    if (top == (1ULL << P)) {
        top >>= 1;
        i++;
    }
    *m = top;
    *e = i;
}

static double u128_to_double(u128 a) {
    uint64_t m, bits;
    int e;
    double d;

    if (is_zero128(a))
        return 0.0;
    round_sig(a, 53, &m, &e);
    bits = ((uint64_t)(e + 1023) << 52) | (m & ((1ULL << 52) - 1));
    copy_bytes(&d, &bits, 8);
    return d;
}

static float u128_to_float(u128 a) {
    uint64_t m;
    uint32_t bits;
    int e;
    float f;

    if (is_zero128(a))
        return 0.0f;
    round_sig(a, 24, &m, &e);
    if (e + 127 >= 255) {
        bits = 0x7f800000u; /* infinity */
    } else {
        bits = ((uint32_t)(e + 127) << 23) | (uint32_t)(m & ((1u << 23) - 1));
    }
    copy_bytes(&f, &bits, 4);
    return f;
}

double __floatuntidf(u128 a) {
    return u128_to_double(a);
}

double __floattidf(u128 a) {
    int neg = (a.hi & SIGN64) != 0;
    double d = u128_to_double(neg ? neg128(a) : a);
    return neg ? -d : d;
}

float __floatuntisf(u128 a) {
    return u128_to_float(a);
}

float __floattisf(u128 a) {
    int neg = (a.hi & SIGN64) != 0;
    float f = u128_to_float(neg ? neg128(a) : a);
    return neg ? -f : f;
}

/* ---- floating point to integer ----------------------------------------- */

/* Truncated magnitude of sig * 2^k, sig < 2^53 and 0 <= k + bits <= 127. */
static u128 sig_to_int(uint64_t sig, int k) {
    u128 r = mk128(0, sig);
    if (k >= 0)
        return shl128(r, (unsigned)k);
    return lshr128(r, (unsigned)-k);
}

static u128 sat_signed(int neg) {
    if (neg)
        return mk128(SIGN64, 0);
    return mk128(~SIGN64, UINT64_MAX);
}

/* Signed result for magnitude mag, saturating when it does not fit. */
static u128 signed_result(u128 mag, int neg) {
    if ((mag.hi & SIGN64) && !(neg && mag.hi == SIGN64 && mag.lo == 0))
        return sat_signed(neg);
    return neg ? neg128(mag) : mag;
}

/* Out-of-range inputs (and NaN) give the saturated value. */
u128 __fixdfti(double d) {
    uint64_t bits;
    int neg, biased, e;
    uint64_t mant;

    copy_bytes(&bits, &d, 8);
    neg = (bits & SIGN64) != 0;
    biased = (int)((bits >> 52) & 0x7ff);
    mant = bits & ((1ULL << 52) - 1);
    if (biased < 1023)
        return zero128(); /* |d| < 1, including zeros and subnormals */
    e = biased - 1023;
    if (e > 127)
        return sat_signed(neg);
    return signed_result(sig_to_int((1ULL << 52) | mant, e - 52), neg);
}

u128 __fixunsdfti(double d) {
    uint64_t bits;
    int neg, biased, e;
    uint64_t mant;

    copy_bytes(&bits, &d, 8);
    neg = (bits & SIGN64) != 0;
    biased = (int)((bits >> 52) & 0x7ff);
    mant = bits & ((1ULL << 52) - 1);
    if (biased < 1023 || neg)
        return zero128();
    e = biased - 1023;
    if (e > 127)
        return mk128(UINT64_MAX, UINT64_MAX);
    return sig_to_int((1ULL << 52) | mant, e - 52);
}

u128 __fixsfti(float f) {
    uint32_t bits;
    int neg, biased, e;
    uint32_t mant;

    copy_bytes(&bits, &f, 4);
    neg = (bits >> 31) != 0;
    biased = (int)((bits >> 23) & 0xff);
    mant = bits & ((1u << 23) - 1);
    if (biased < 127)
        return zero128();
    e = biased - 127;
    if (e > 127)
        return sat_signed(neg);
    return signed_result(sig_to_int((1ULL << 23) | mant, e - 23), neg);
}

u128 __fixunssfti(float f) {
    uint32_t bits;
    int neg, biased, e;
    uint32_t mant;

    copy_bytes(&bits, &f, 4);
    neg = (bits >> 31) != 0;
    biased = (int)((bits >> 23) & 0xff);
    mant = bits & ((1u << 23) - 1);
    if (biased < 127 || neg)
        return zero128();
    e = biased - 127;
    if (e > 127)
        return mk128(UINT64_MAX, UINT64_MAX);
    return sig_to_int((1ULL << 23) | mant, e - 23);
}

#ifdef __ANDOC_WINDOWS__   /* both Windows targets; -posix does not define _WIN64 */
#undef __udivti3
#undef __umodti3
#undef __udivmodti4
#undef __divti3
#undef __modti3
#undef __multi3
#undef __ashlti3
#undef __lshrti3
#undef __ashrti3
#undef __fixdfti
#undef __fixunsdfti
#undef __fixsfti
#undef __fixunssfti

static __int128 ti(u128 v) {
    __int128 r;
    copy_bytes(&r, &v, 16);
    return r;
}

__int128 __udivti3(u128 a, u128 b) { return ti(__andoc_udivti3(a, b)); }
__int128 __umodti3(u128 a, u128 b) { return ti(__andoc_umodti3(a, b)); }
__int128 __udivmodti4(u128 a, u128 b, u128 *rem) { return ti(__andoc_udivmodti4(a, b, rem)); }
__int128 __divti3(u128 a, u128 b) { return ti(__andoc_divti3(a, b)); }
__int128 __modti3(u128 a, u128 b) { return ti(__andoc_modti3(a, b)); }
__int128 __multi3(u128 a, u128 b) { return ti(__andoc_multi3(a, b)); }
__int128 __ashlti3(u128 a, int b) { return ti(__andoc_ashlti3(a, b)); }
__int128 __lshrti3(u128 a, int b) { return ti(__andoc_lshrti3(a, b)); }
__int128 __ashrti3(u128 a, int b) { return ti(__andoc_ashrti3(a, b)); }
__int128 __fixdfti(double d) { return ti(__andoc_fixdfti(d)); }
__int128 __fixunsdfti(double d) { return ti(__andoc_fixunsdfti(d)); }
__int128 __fixsfti(float f) { return ti(__andoc_fixsfti(f)); }
__int128 __fixunssfti(float f) { return ti(__andoc_fixunssfti(f)); }
#endif
