/*
 * Differential test for the aarch64 binary128 soft-float helpers.
 *
 * Built twice (andoc-compiled and gcc-compiled, both linking the helpers by
 * name), run under qemu, and the outputs compared. Each operation runs a set
 * of handpicked edge cases (all pairs of them for binary operations) plus
 * deterministic pseudo-random cases.
 *
 * Usage: rt_test [-n RANDOM_CASES] [-v] [OP...]
 *   default: one line per operation: "OP count hash"; the hash covers every
 *            canonicalized result, so equal output means equal results.
 *   -v:      one line per case: "OP index a0 a1 b0 b1 r0 r1" (64-bit hex),
 *            used to locate mismatches after the hashes differ.
 * Exit status is non-zero if a libgcc return-value convention is violated.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t lo, hi; } u128;

extern long double __addtf3(long double, long double);
extern long double __subtf3(long double, long double);
extern long double __multf3(long double, long double);
extern long double __divtf3(long double, long double);
extern long double __negtf2(long double);
extern int __eqtf2(long double, long double);
extern int __netf2(long double, long double);
extern int __lttf2(long double, long double);
extern int __letf2(long double, long double);
extern int __gttf2(long double, long double);
extern int __getf2(long double, long double);
extern int __unordtf2(long double, long double);
extern long double __extendsftf2(float);
extern long double __extenddftf2(double);
extern float __trunctfsf2(long double);
extern double __trunctfdf2(long double);
extern long double __floatsitf(int);
extern long double __floatunsitf(unsigned int);
extern long double __floatditf(long long);
extern long double __floatunditf(unsigned long long);
extern int __fixtfsi(long double);
extern unsigned int __fixunstfsi(long double);
extern long long __fixtfdi(long double);
extern unsigned long long __fixunstfdi(long double);

static const uint64_t SIGN = 0x8000000000000000ULL;
static const uint64_t QNAN_HI = 0x7fff800000000000ULL;

/* ---- deterministic PRNG (xorshift64*) ---------------------------------- */

static uint64_t rng_state;

static void rng_seed(uint64_t s) { rng_state = s ? s : 0x9e3779b97f4a7c15ULL; }

static uint64_t rnd(void) {
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 0x2545f4914f6cdd1dULL;
}

static uint64_t rnd_below(uint64_t n) { return rnd() % n; }

/* ---- binary128 bit patterns -------------------------------------------- */

static u128 mk(uint64_t hi, uint64_t lo) {
    u128 r;
    r.hi = hi;
    r.lo = lo;
    return r;
}

static long double tf_ld(u128 b) {
    long double x;
    memcpy(&x, &b, 16);
    return x;
}

static u128 ld_tf(long double x) {
    u128 b;
    memcpy(&b, &x, 16);
    return b;
}

static int tf_isnan(u128 b) {
    return ((b.hi >> 48) & 0x7fff) == 0x7fff && ((b.hi & 0xffffffffffffULL) | b.lo) != 0;
}

static u128 tf_set_exp(u128 b, uint64_t e) {
    b.hi = (b.hi & ~(0x7fffULL << 48)) | ((e & 0x7fff) << 48);
    return b;
}

/* Random binary128 with an exponent drawn from a mix of ranges. */
static u128 rand_tf(void) {
    u128 b = mk(rnd(), rnd());
    uint64_t sel = rnd_below(20);
    if (sel < 12) {
        /* around 1.0 and the float/double ranges */
        uint64_t e = 16383 + rnd_below(40) - 20;
        b = tf_set_exp(b, e);
    } else if (sel < 14) {
        b = tf_set_exp(b, rnd_below(4));       /* zero / subnormal range */
    } else if (sel < 15) {
        b = tf_set_exp(b, 0x7ffe - rnd_below(4));
    } else if (sel < 17) {
        b = tf_set_exp(b, 16383 + rnd_below(2400) - 1200);
    }
    if (rnd_below(4) == 0) {
        /* clear the low k fraction bits: short values, exact ties after rounding */
        int k = (int)rnd_below(113);
        if (k >= 64) {
            b.lo = 0;
            b.hi &= ~((1ULL << (k - 64)) - 1);
        } else {
            b.lo &= ~((1ULL << k) - 1);
        }
    }
    return b;
}

/* Second operand for binary ops: often near the first (cancellation). */
static u128 rand_tf_near(u128 a) {
    u128 b;
    switch (rnd_below(5)) {
    case 0:
        return rand_tf();
    case 1:
        b = tf_set_exp(mk(rnd(), rnd()), ((a.hi >> 48) & 0x7fff) + rnd_below(7) - 3);
        return b;
    case 2:
        b.hi = a.hi ^ SIGN;
        b.lo = a.lo ^ (rnd() & 0xff);
        return b;
    case 3:
        b = a;
        b.hi ^= SIGN;
        b.lo ^= 1ULL << rnd_below(64);
        return b;
    default:
        b = a;
        b.hi ^= (rnd_below(2) ? SIGN : 0);
        b = tf_set_exp(b, ((a.hi >> 48) & 0x7fff) + rnd_below(3) - 1);
        return b;
    }
}

/* ---- edge values -------------------------------------------------------- */

static u128 edges[64];
static int nedges;

static void add_edge(u128 b) { edges[nedges++] = b; }

static void init_edges(void) {
    /* special values, boundaries and rounding ties */
    nedges = 0;
    add_edge(mk(0, 0));                              /* +0 */
    add_edge(mk(SIGN, 0));                           /* -0 */
    add_edge(mk(0x7fff000000000000ULL, 0));          /* +inf */
    add_edge(mk(0xffff000000000000ULL, 0));          /* -inf */
    add_edge(mk(QNAN_HI, 0));                        /* quiet NaN */
    add_edge(mk(0xffff800000000000ULL, 1));          /* -NaN with payload */
    add_edge(mk(0x7fff000000000000ULL, 1));          /* signalling NaN */
    add_edge(mk(0, 1));                              /* min subnormal */
    add_edge(mk(0, 0xffffffffffffffffULL));          /* max subnormal-ish */
    add_edge(mk(0x0000ffffffffffffULL, 0xffffffffffffffffULL)); /* max subnormal */
    add_edge(mk(0x0001000000000000ULL, 0));          /* min normal */
    add_edge(mk(0x7ffeffffffffffffULL, 0xffffffffffffffffULL)); /* max finite */
    add_edge(mk(0x3fff000000000000ULL, 0));          /* 1.0 */
    add_edge(mk(0xbfff000000000000ULL, 0));          /* -1.0 */
    add_edge(mk(0x3fff000000000001ULL, 0));          /* 1 + 2^-112 */
    add_edge(mk(0x3ffeffffffffffffULL, 0xffffffffffffffffULL)); /* 1 - 2^-113 */
    add_edge(mk(0x3fff000000000000ULL, 1));          /* 1 + 2^-113 (rounds to 1 + ulp tie region) */
    add_edge(mk(0x3fff800000000000ULL, 0));          /* 1.5 */
    add_edge(mk(0x3ffe000000000000ULL, 0));          /* 0.5 */
    add_edge(mk(0x3ffd000000000000ULL, 0));          /* 0.25 */
    add_edge(mk(0x401e000000000000ULL, 0));          /* 2^31 */
    add_edge(mk(0x401d000000000000ULL, 0));          /* 2^30 */
    add_edge(mk(0x403e000000000000ULL, 0));          /* 2^63 */
    add_edge(mk(0x403f000000000000ULL, 0));          /* 2^64 */
    add_edge(mk(0x403dfffe00000000ULL, 0));          /* just under 2^63 */
    add_edge(mk(0x4042000000000000ULL, 0));          /* 2^67 */
    add_edge(mk(0x400c000000000000ULL, 0));          /* 3 */
    add_edge(mk(0x4000000000000000ULL, 0));          /* 2 */
    add_edge(mk(0x3ff0000000000000ULL, 0));          /* large finite, exponent 0x3ff */
    add_edge(mk(0x0000800000000000ULL, 0));          /* subnormal 2^-16383 (half of min normal) */
    add_edge(mk(0, 0x8000000000000000ULL));          /* subnormal, top fraction bit below 2^-16383 */
    add_edge(mk(0x3fff000000000000ULL, 0x8000000000000000ULL)); /* 1 + 2^-65 (halfway pattern) */
    add_edge(mk(0x3fffffffffffffffULL, 0xffffffffffffffffULL)); /* just below 2 */
    add_edge(mk(0x4330000000000000ULL, 0));         /* 2^52 region */
    add_edge(mk(0x4000000000000000ULL, 0x0000000000000001ULL)); /* 2 + ulp */
}

/* ---- output ------------------------------------------------------------- */

static int verbose;
static uint64_t hash;
static long ncases;
static int failures;
static const char *cur_op;

static void hash_word(uint64_t w) {
    int i;
    for (i = 0; i < 8; i++) {
        hash ^= (w >> (8 * i)) & 0xff;
        hash *= 0x100000001b3ULL;
    }
}

/* Records one case: inputs and canonical result words. */
static void record(long idx, uint64_t a0, uint64_t a1, uint64_t b0, uint64_t b1,
                   uint64_t r0, uint64_t r1) {
    ncases++;
    hash_word(r0);
    hash_word(r1);
    if (verbose)
        printf("%s %ld %016llx %016llx %016llx %016llx %016llx %016llx\n", cur_op, idx,
               (unsigned long long)a0, (unsigned long long)a1, (unsigned long long)b0,
               (unsigned long long)b1, (unsigned long long)r0, (unsigned long long)r1);
}

static void record_tf(long idx, u128 a, u128 b, u128 r) {
    uint64_t r0 = r.lo;
    uint64_t r1 = r.hi;
    if (tf_isnan(r)) {
        r0 = 0;
        r1 = QNAN_HI;
    }
    record(idx, a.lo, a.hi, b.lo, b.hi, r0, r1);
}

static void check_convention(long idx, u128 a, u128 b, int op, int r) {
    int unord = tf_isnan(a) || tf_isnan(b);
    int bad = 0;
    if (!unord)
        return;
    switch (op) {
    case 0: bad = r == 0; break;       /* eq: nonzero when unordered */
    case 1: bad = r == 0; break;       /* ne */
    case 2: bad = r <= 0; break;       /* lt/le: positive when unordered */
    case 3: bad = r <= 0; break;
    case 4: bad = r >= 0; break;       /* gt/ge: negative when unordered */
    case 5: bad = r >= 0; break;
    }
    if (bad) {
        if (failures < 20)
            printf("CONVENTION %s %ld: unordered returned %d\n", cur_op, idx, r);
        failures++;
    }
}

/* ---- per-operation drivers ---------------------------------------------- */

static long ncount;

static void run_arith(int op) {
    long i;
    long n = 0;
    int ia;
    int ib;
    rng_seed(0x1234567 + op);
    /* all pairs of edge values */
    for (ia = 0; ia < nedges; ia++)
        for (ib = 0; ib < nedges; ib++) {
            u128 a = edges[ia];
            u128 b = edges[ib];
            long double x = tf_ld(a);
            long double y = tf_ld(b);
            long double r;
            if (op == 0) r = __addtf3(x, y);
            else if (op == 1) r = __subtf3(x, y);
            else if (op == 2) r = __multf3(x, y);
            else r = __divtf3(x, y);
            record_tf(n, a, b, ld_tf(r));
            n++;
        }
    for (i = 0; i < ncount; i++) {
        u128 a = rand_tf();
        u128 b = rand_tf_near(a);
        long double r;
        if (op == 0) r = __addtf3(tf_ld(a), tf_ld(b));
        else if (op == 1) r = __subtf3(tf_ld(a), tf_ld(b));
        else if (op == 2) r = __multf3(tf_ld(a), tf_ld(b));
        else r = __divtf3(tf_ld(a), tf_ld(b));
        record_tf(n, a, b, ld_tf(r));
        n++;
    }
}

static void run_neg(void) {
    long i;
    long n = 0;
    int ia;
    rng_seed(0x7654321);
    for (ia = 0; ia < nedges; ia++) {
        u128 a = edges[ia];
        record_tf(n, a, mk(0, 0), ld_tf(__negtf2(tf_ld(a))));
        n++;
    }
    for (i = 0; i < ncount; i++) {
        u128 a = rand_tf();
        record_tf(n, a, mk(0, 0), ld_tf(__negtf2(tf_ld(a))));
        n++;
    }
}

/* op: 0 eq 1 ne 2 lt 3 le 4 gt 5 ge 6 unord */
static void run_cmp(int op) {
    long i;
    long n = 0;
    int ia;
    int ib;
    rng_seed(0x5555 + op);
    for (ia = 0; ia < nedges; ia++)
        for (ib = 0; ib < nedges; ib++) {
            u128 a = edges[ia];
            u128 b = edges[ib];
            long double x = tf_ld(a);
            long double y = tf_ld(b);
            int r = 0;
            switch (op) {
            case 0: r = __eqtf2(x, y); break;
            case 1: r = __netf2(x, y); break;
            case 2: r = __lttf2(x, y); break;
            case 3: r = __letf2(x, y); break;
            case 4: r = __gttf2(x, y); break;
            case 5: r = __getf2(x, y); break;
            default: r = __unordtf2(x, y); break;
            }
            if (op < 6)
                check_convention(n, a, b, op, r);
            record(n, a.lo, a.hi, b.lo, b.hi, (uint64_t)(op < 6 ? (r == 0 ? 0 : 1) : (r != 0)), 0);
            n++;
        }
    for (i = 0; i < ncount; i++) {
        u128 a = rand_tf();
        u128 b = rand_tf_near(a);
        long double x = tf_ld(a);
        long double y = tf_ld(b);
        int r = 0;
        switch (op) {
        case 0: r = __eqtf2(x, y); break;
        case 1: r = __netf2(x, y); break;
        case 2: r = __lttf2(x, y); break;
        case 3: r = __letf2(x, y); break;
        case 4: r = __gttf2(x, y); break;
        case 5: r = __getf2(x, y); break;
        default: r = __unordtf2(x, y); break;
        }
        if (op < 6)
            check_convention(n, a, b, op, r);
        record(n, a.lo, a.hi, b.lo, b.hi, (uint64_t)(op < 6 ? (r == 0 ? 0 : 1) : (r != 0)), 0);
        n++;
    }
}

static void run_extend(int dbl) {
    long i;
    long n = 0;
    rng_seed(dbl ? 0xd0d0 : 0xf0f0);
    for (i = 0; i < ncount + 2000; i++) {
        uint64_t bits;
        u128 r;
        if (dbl) {
            double d;
            uint64_t u = i < 100 ? (uint64_t)i * 0x0010000000000001ULL : rnd();
            if (i >= 100 && rnd_below(2)) u = tf_set_exp(mk(u, 0), 1023 + rnd_below(60) - 30).hi;
            bits = u;
            memcpy(&d, &bits, 8);
            r = ld_tf(__extenddftf2(d));
            record_tf(n, mk(0, bits), mk(0, 0), r);
        } else {
            float f;
            uint32_t w = (uint32_t)(i < 100 ? (uint64_t)i * 0x00100001ULL : rnd());
            if (i >= 100 && rnd_below(2)) w = (uint32_t)((w & 0x807fffffu) | ((uint32_t)(127 + rnd_below(40) - 20) << 23));
            memcpy(&f, &w, 4);
            r = ld_tf(__extendsftf2(f));
            record_tf(n, mk(0, w), mk(0, 0), r);
        }
        n++;
    }
}

static void run_trunc(int dbl) {
    long i;
    long n = 0;
    int ia;
    rng_seed(dbl ? 0x1d1d : 0x2e2e);
    for (ia = 0; ia < nedges; ia++) {
        u128 a = edges[ia];
        if (dbl) {
            double d = __trunctfdf2(tf_ld(a));
            uint64_t bits;
            memcpy(&bits, &d, 8);
            record(n, a.lo, a.hi, 0, 0, bits, 0);
        } else {
            float f = __trunctfsf2(tf_ld(a));
            uint32_t w;
            memcpy(&w, &f, 4);
            record(n, a.lo, a.hi, 0, 0, w, 0);
        }
        n++;
    }
    for (i = 0; i < ncount + 2000; i++) {
        u128 a = rand_tf();
        if (dbl) {
            /* concentrate on the double range including subnormal results */
            if (rnd_below(2))
                a = tf_set_exp(a, 16383 + rnd_below(2300) - 1150);
            double d = __trunctfdf2(tf_ld(a));
            uint64_t bits;
            memcpy(&bits, &d, 8);
            record(n, a.lo, a.hi, 0, 0, bits, 0);
        } else {
            if (rnd_below(2))
                a = tf_set_exp(a, 16383 + rnd_below(300) - 150);
            float f = __trunctfsf2(tf_ld(a));
            uint32_t w;
            memcpy(&w, &f, 4);
            record(n, a.lo, a.hi, 0, 0, w, 0);
        }
        n++;
    }
}

static void run_fromint(int kind) {
    long i;
    long n = 0;
    rng_seed(0x3c3c + kind);
    for (i = 0; i < ncount + 2000; i++) {
        uint64_t v = rnd();
        u128 r;
        int shift = (int)rnd_below(64);
        if (i < 16) v = (uint64_t)i - 8;
        else if (i < 24) v = i == 16 ? 0x8000000000000000ULL : 0x7fffffffffffffffULL;
        v >>= (rnd_below(3) == 0 ? shift : 0);
        switch (kind) {
        case 0: r = ld_tf(__floatsitf((int)v)); break;
        case 1: r = ld_tf(__floatunsitf((unsigned int)v)); break;
        case 2: r = ld_tf(__floatditf((long long)v)); break;
        default: r = ld_tf(__floatunditf(v)); break;
        }
        record_tf(n, mk(0, v), mk(0, 0), r);
        n++;
    }
}

static void run_fix(int kind) {
    long i;
    long n = 0;
    int ia;
    rng_seed(0x4d4d + kind);
    for (i = 0; i < nedges + ncount + 2000; i++) {
        u128 a;
        uint64_t res = 0;
        if (i < nedges) a = edges[i];
        else {
            a = rand_tf();
            if (rnd_below(2))
                a = tf_set_exp(a, 16383 + rnd_below(80) - 4);
        }
        switch (kind) {
        case 0: res = (uint64_t)(int64_t)__fixtfsi(tf_ld(a)); break;
        case 1: res = (uint64_t)__fixunstfsi(tf_ld(a)); break;
        case 2: res = (uint64_t)__fixtfdi(tf_ld(a)); break;
        default: res = __fixunstfdi(tf_ld(a)); break;
        }
        record(n, a.lo, a.hi, 0, 0, res, 0);
        n++;
    }
    (void)ia;
}

static void run_op(const char *name) {
    cur_op = name;
    hash = 0xcbf29ce484222325ULL;
    ncases = 0;
    if (!strcmp(name, "add")) run_arith(0);
    else if (!strcmp(name, "sub")) run_arith(1);
    else if (!strcmp(name, "mul")) run_arith(2);
    else if (!strcmp(name, "div")) run_arith(3);
    else if (!strcmp(name, "neg")) run_neg();
    else if (!strcmp(name, "eq")) run_cmp(0);
    else if (!strcmp(name, "ne")) run_cmp(1);
    else if (!strcmp(name, "lt")) run_cmp(2);
    else if (!strcmp(name, "le")) run_cmp(3);
    else if (!strcmp(name, "gt")) run_cmp(4);
    else if (!strcmp(name, "ge")) run_cmp(5);
    else if (!strcmp(name, "unord")) run_cmp(6);
    else if (!strcmp(name, "extendsftf2")) run_extend(0);
    else if (!strcmp(name, "extenddftf2")) run_extend(1);
    else if (!strcmp(name, "trunctfsf2")) run_trunc(0);
    else if (!strcmp(name, "trunctfdf2")) run_trunc(1);
    else if (!strcmp(name, "floatsitf")) run_fromint(0);
    else if (!strcmp(name, "floatunsitf")) run_fromint(1);
    else if (!strcmp(name, "floatditf")) run_fromint(2);
    else if (!strcmp(name, "floatunditf")) run_fromint(3);
    else if (!strcmp(name, "fixtfsi")) run_fix(0);
    else if (!strcmp(name, "fixunstfsi")) run_fix(1);
    else if (!strcmp(name, "fixtfdi")) run_fix(2);
    else if (!strcmp(name, "fixunstfdi")) run_fix(3);
    else {
        fprintf(stderr, "unknown operation: %s\n", name);
        exit(2);
    }
    if (!verbose)
        printf("%s %ld %016llx\n", name, ncases, (unsigned long long)hash);
}

static const char *all_ops[] = {
    "add", "sub", "mul", "div", "neg", "eq", "ne", "lt", "le", "gt", "ge", "unord",
    "extendsftf2", "extenddftf2", "trunctfsf2", "trunctfdf2", "floatsitf", "floatunsitf",
    "floatditf", "floatunditf", "fixtfsi", "fixunstfsi", "fixtfdi", "fixunstfdi",
};

int main(int argc, char **argv) {
    int i;
    int nops = 0;
    const char *ops[64];
    ncount = 200000;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v"))
            verbose = 1;
        else if (!strcmp(argv[i], "-n") && i + 1 < argc)
            ncount = atol(argv[++i]);
        else if (argv[i][0] == '-') {
            fprintf(stderr, "usage: rt_test [-n CASES] [-v] [OP...]\n");
            return 2;
        } else
            ops[nops++] = argv[i];
    }
    if (nops == 0) {
        for (i = 0; i < (int)(sizeof(all_ops) / sizeof(all_ops[0])); i++)
            ops[nops++] = all_ops[i];
    }
    init_edges();
    for (i = 0; i < nops; i++)
        run_op(ops[i]);
    if (failures) {
        printf("FAILED: %d convention violations\n", failures);
        return 1;
    }
    return 0;
}
