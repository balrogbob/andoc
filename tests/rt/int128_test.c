/*
 * Differential test of runtime/int128.c. Built with the host gcc, it links
 * either a gcc-compiled or an andoc-compiled copy of the helpers whose symbols
 * were renamed with a "andoc_" prefix (see int128_check.sh), so the native
 * __int128 operators in this file still call libgcc's own helpers.
 *
 *   int128_test [RUNS]
 *
 * Exit status is 0 when every helper agrees with the native result on all
 * edge and random cases.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef __int128 i128;
typedef unsigned __int128 u128;

extern i128 andoc___multi3(i128, i128);
extern i128 andoc___divti3(i128, i128);
extern i128 andoc___modti3(i128, i128);
extern u128 andoc___udivti3(u128, u128);
extern u128 andoc___umodti3(u128, u128);
extern u128 andoc___udivmodti4(u128, u128, u128 *);
extern i128 andoc___ashlti3(i128, int);
extern i128 andoc___lshrti3(i128, int);
extern i128 andoc___ashrti3(i128, int);
extern double andoc___floattidf(i128);
extern double andoc___floatuntidf(u128);
extern float andoc___floattisf(i128);
extern float andoc___floatuntisf(u128);
extern i128 andoc___fixdfti(double);
extern u128 andoc___fixunsdfti(double);
extern i128 andoc___fixsfti(float);
extern u128 andoc___fixunssfti(float);

enum {
    OP_MUL, OP_DIVTI, OP_MODTI, OP_UDIVTI, OP_UMODTI, OP_UDIVMOD,
    OP_ASHL, OP_LSHR, OP_ASHR,
    OP_FLTDI, OP_FLTUDI, OP_FLTSF, OP_FLTUSF,
    OP_FIXDI, OP_FIXUDI, OP_FIXSF, OP_FIXUSF,
    NOPS
};

static const char *opname[NOPS] = {
    "__multi3", "__divti3", "__modti3", "__udivti3", "__umodti3", "__udivmodti4",
    "__ashlti3", "__lshrti3", "__ashrti3",
    "__floattidf", "__floatuntidf", "__floattisf", "__floatuntisf",
    "__fixdfti", "__fixunsdfti", "__fixsfti", "__fixunssfti",
};

static long ncase[NOPS], nfail[NOPS];

static uint64_t rng_state = 0x9e3779b97f4a7c15ULL;

static uint64_t rnd64(void) { /* splitmix64 */
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

/* Random 128-bit value with a random number of significant bits. */
static u128 rnd128(void) {
    u128 v = ((u128)rnd64() << 64) | rnd64();
    unsigned bits = (unsigned)(rnd64() % 129);
    if (bits < 128)
        v &= (((u128)1 << bits) - 1);
    return v;
}

#define MAXE 1024
static u128 edge[MAXE];
static int nedge;

static void add_edge(u128 v) {
    if (nedge < MAXE)
        edge[nedge++] = v;
}

static void build_edges(void) {
    int k;
    add_edge(0); add_edge(1); add_edge(2); add_edge(3); add_edge(7);
    add_edge(10); add_edge(1000000007); add_edge((u128)UINT64_MAX * 3);
    add_edge((u128)-1); add_edge((u128)-2); add_edge((u128)-7);
    for (k = 0; k < 128; k++) {
        u128 p = (u128)1 << k;
        add_edge(p);
        add_edge(p - 1);
        add_edge(-p);
        add_edge(p + (p >> 1));
    }
}

static void hex128(char *buf, u128 v) {
    sprintf(buf, "%016llx%016llx", (unsigned long long)(uint64_t)(v >> 64),
            (unsigned long long)(uint64_t)v);
}

static void report128(int op, u128 a, u128 b, u128 got, u128 want) {
    char sa[33], sb[33], sg[33], sw[33];
    nfail[op]++;
    if (nfail[op] > 3)
        return;
    hex128(sa, a);
    hex128(sb, b);
    hex128(sg, got);
    hex128(sw, want);
    printf("MISMATCH %s a=%s b=%s got=%s want=%s\n", opname[op], sa, sb, sg, sw);
}

static void reportd(int op, uint64_t in, double got, double want) {
    nfail[op]++;
    if (nfail[op] <= 3)
        printf("MISMATCH %s in=%016llx got=%a want=%a\n", opname[op],
               (unsigned long long)in, got, want);
}

static void reportf(int op, uint32_t in, float got, float want) {
    nfail[op]++;
    if (nfail[op] <= 3)
        printf("MISMATCH %s in=%08x got=%a want=%a\n", opname[op], in,
               (double)got, (double)want);
}

static int same_d(double a, double b) { return memcmp(&a, &b, 8) == 0; }
static int same_f(float a, float b) { return memcmp(&a, &b, 4) == 0; }

static void check_pair(u128 ua, u128 ub) {
    i128 a = (i128)ua, b = (i128)ub;
    i128 min = (i128)((u128)1 << 127);
    u128 r;
    u128 q;

    ncase[OP_MUL]++;
    if (andoc___multi3(a, b) != a * b)
        report128(OP_MUL, ua, ub, (u128)andoc___multi3(a, b), ua * ub);

    if (ub != 0) {
        ncase[OP_UDIVTI]++;
        if (andoc___udivti3(ua, ub) != ua / ub)
            report128(OP_UDIVTI, ua, ub, andoc___udivti3(ua, ub), ua / ub);
        ncase[OP_UMODTI]++;
        if (andoc___umodti3(ua, ub) != ua % ub)
            report128(OP_UMODTI, ua, ub, andoc___umodti3(ua, ub), ua % ub);
        ncase[OP_UDIVMOD]++;
        q = andoc___udivmodti4(ua, ub, &r);
        if (q != ua / ub || r != ua % ub)
            report128(OP_UDIVMOD, ua, ub, q, ua / ub);
    }

    /* Signed: skip the zero divisor and MIN / -1 (overflows, traps natively). */
    if (b != 0 && !(a == min && b == -1)) {
        ncase[OP_DIVTI]++;
        if (andoc___divti3(a, b) != a / b)
            report128(OP_DIVTI, ua, ub, (u128)andoc___divti3(a, b), (u128)(a / b));
        ncase[OP_MODTI]++;
        if (andoc___modti3(a, b) != a % b)
            report128(OP_MODTI, ua, ub, (u128)andoc___modti3(a, b), (u128)(a % b));
    }
}

static void check_shift(u128 ua, int n) {
    i128 a = (i128)ua;
    ncase[OP_ASHL]++;
    if (andoc___ashlti3(a, n) != (i128)(ua << n))
        report128(OP_ASHL, ua, (u128)n, (u128)andoc___ashlti3(a, n), ua << n);
    ncase[OP_LSHR]++;
    if (andoc___lshrti3(a, n) != (i128)(ua >> n))
        report128(OP_LSHR, ua, (u128)n, (u128)andoc___lshrti3(a, n), ua >> n);
    ncase[OP_ASHR]++;
    if (andoc___ashrti3(a, n) != a >> n)
        report128(OP_ASHR, ua, (u128)n, (u128)andoc___ashrti3(a, n), (u128)(a >> n));
}

static void check_int_to_float(u128 ua) {
    i128 a = (i128)ua;
    double d;
    float f;

    ncase[OP_FLTDI]++;
    d = andoc___floattidf(a);
    if (!same_d(d, (double)a))
        reportd(OP_FLTDI, (uint64_t)ua, d, (double)a);
    ncase[OP_FLTUDI]++;
    d = andoc___floatuntidf(ua);
    if (!same_d(d, (double)ua))
        reportd(OP_FLTUDI, (uint64_t)ua, d, (double)ua);
    ncase[OP_FLTSF]++;
    f = andoc___floattisf(a);
    if (!same_f(f, (float)a))
        reportf(OP_FLTSF, (uint32_t)ua, f, (float)a);
    ncase[OP_FLTUSF]++;
    f = andoc___floatuntisf(ua);
    if (!same_f(f, (float)ua))
        reportf(OP_FLTUSF, (uint32_t)ua, f, (float)ua);
}

static void check_double_to_int(double d) {
    if (d > -1.7e38 && d < 1.7e38) {
        i128 want = (i128)d;
        ncase[OP_FIXDI]++;
        if (andoc___fixdfti(d) != want)
            report128(OP_FIXDI, 0, 0, (u128)andoc___fixdfti(d), (u128)want);
    }
    if (d >= 0 && d < 3.4e38) {
        u128 want = (u128)d;
        ncase[OP_FIXUDI]++;
        if (andoc___fixunsdfti(d) != want)
            report128(OP_FIXUDI, 0, 0, andoc___fixunsdfti(d), want);
    }
}

static void check_float_to_int(float f) {
    if (f > -1.7e38f && f < 1.7e38f) {
        i128 want = (i128)f;
        ncase[OP_FIXSF]++;
        if (andoc___fixsfti(f) != want)
            report128(OP_FIXSF, 0, 0, (u128)andoc___fixsfti(f), (u128)want);
    }
    if (f >= 0 && f < 3.4e38f) {
        u128 want = (u128)f;
        ncase[OP_FIXUSF]++;
        if (andoc___fixunssfti(f) != want)
            report128(OP_FIXUSF, 0, 0, andoc___fixunssfti(f), want);
    }
}

/* Random doubles/floats with random sign, exponent in range and mantissa. */
static double rnd_double(void) {
    uint64_t bits = rnd64();
    uint64_t biased = 1000 + rnd64() % 151;
    bits = (bits & 0x800fffffffffffffULL) | (biased << 52);
    double d;
    memcpy(&d, &bits, 8);
    return d;
}

static float rnd_float(void) {
    uint32_t bits = (uint32_t)rnd64();
    uint32_t biased = 100 + (uint32_t)(rnd64() % 155);
    bits = (bits & 0x807fffffu) | (biased << 23);
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

int main(int argc, char **argv) {
    long runs = argc > 1 ? strtol(argv[1], 0, 10) : 200000;
    long i, j, k;
    int total = 0, op;

    build_edges();

    for (i = 0; i < nedge; i++) {
        for (j = 0; j < nedge; j++)
            check_pair(edge[i], edge[j]);
        for (k = 0; k < 128; k++) {
            check_shift(edge[i], (int)k);
        }
        check_int_to_float(edge[i]);
        check_double_to_int((double)(i128)edge[i]);
        check_double_to_int(-(double)(i128)edge[i]);
        check_float_to_int((float)(i128)edge[i]);
        check_float_to_int(-(float)(i128)edge[i]);
    }

    for (i = 0; i < runs; i++) {
        u128 a = rnd128(), b = rnd128();
        check_pair(a, b);
        check_shift(a, (int)(rnd64() % 128));
        check_int_to_float(a);
        check_double_to_int(rnd_double());
        check_double_to_int(-rnd_double());
        check_float_to_int(rnd_float());
        check_float_to_int(-rnd_float());
        /* Fractions near the integer boundaries. */
        check_double_to_int((double)(i128)a + 0.5);
        check_double_to_int((double)(i128)b - 0.25);
    }

    for (op = 0; op < NOPS; op++) {
        total += (int)nfail[op];
        printf("%-16s %8ld cases %6ld failures\n", opname[op], ncase[op], nfail[op]);
    }
    printf("%s\n", total ? "int128: FAIL" : "int128: ok");
    return total != 0;
}
