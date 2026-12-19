/* Structs and unions passed, returned and stored by value: every size the
 * ABI distinguishes (1..64 bytes), integer / floating / HFA / mixed /
 * union / nested / array / packed members, many argument positions
 * (register and stack), variadic callees, chained calls, recursion,
 * function pointers, and callees that modify their argument.
 *
 * The expected values are worked out here in plain C, not by calling the
 * functions under test. */
#include "test.h"
#include <stdarg.h>

static long ref_sum(const unsigned char *p, int n) {
    long t = 0;
    for (int i = 0; i < n; i++)
        t += p[i] * (i + 1);
    return t;
}

/* --- Byte structs of every size the test uses ------------------------------
 * Each size gets a constructor, a by-value consumer, a by-value modifier and
 * a check that runs all three. Element b[0] of mk(5) is 35 and no byte
 * reaches 255 after the increment, so no wrap-around is involved. */
#define BYTES(N)                                                             \
    struct B##N { unsigned char b[N]; };                                      \
    static struct B##N mk_##N(int seed) {                                     \
        struct B##N s;                                                        \
        for (int i = 0; i < N; i++)                                           \
            s.b[i] = (unsigned char)(seed * 7 + i * 3);                       \
        return s;                                                             \
    }                                                                         \
    static long sum_##N(struct B##N s) {                                      \
        long t = 0;                                                           \
        for (int i = 0; i < N; i++)                                           \
            t += s.b[i] * (i + 1);                                            \
        return t;                                                             \
    }                                                                         \
    static struct B##N inc_##N(struct B##N s) {                               \
        for (int i = 0; i < N; i++)                                           \
            s.b[i]++;                                                         \
        return s;                                                             \
    }                                                                         \
    static void check_##N(void) {                                             \
        struct B##N v = mk_##N(5);                                            \
        ASSERT(N, sizeof(struct B##N));                                       \
        ASSERT(ref_sum(v.b, N), sum_##N(v));                                  \
        struct B##N w = inc_##N(v);                                           \
        ASSERT(v.b[0] + 1, w.b[0]);                                           \
        ASSERT(ref_sum(v.b, N), sum_##N(v)); /* the caller's copy is unchanged */ \
        ASSERT(ref_sum(w.b, N), sum_##N(w));                                  \
    }

BYTES(1)
BYTES(2)
BYTES(3)
BYTES(4)
BYTES(7)
BYTES(8)
BYTES(12)
BYTES(16)
BYTES(17)
BYTES(24)
BYTES(32)
BYTES(64)

/* --- Named member shapes ----------------------------------------------------- */

struct I1 { int a; };
struct I2 { long a, b; };
struct D2 { double x, y; };
struct D4 { double d[4]; };                 /* HFA on aarch64, memory on x86_64 */
struct F2 { float x, y; };
struct F3 { float x, y, z; };
struct F4 { float f[4]; };                  /* HFA of four floats */
struct MID { int a; double d; };            /* int + double */
struct MFI { float f; int i; };             /* float + int */
struct MDI { double d; long l; };
struct Nest { struct MID m; struct F2 f; char c; };
struct Arr { int a[3]; char c; };
struct ArrD { double d[2]; float f[1]; };
struct Mixed { char c; short s; int i; long l; float f; double d; };
struct Big { long a[8]; };
struct Pk { char c; long l; } __attribute__((packed));   /* misaligned long */
struct PkD { char c; double d; int i; } __attribute__((packed));
union U1 { int i; float f; };
union UD { double d; long l[2]; };
union UC { char c[5]; short s; };
struct Holder { int tag; struct I2 v; struct D2 d; union UD u; };

static struct I1 mk_i1(int a) { struct I1 r = {a}; return r; }
static struct I2 mk_i2(long s) { struct I2 r; r.a = s; r.b = s * 2; return r; }
static struct D2 mk_d2(double x, double y) { struct D2 r = {x, y}; return r; }
static struct D4 mk_d4(double s) {
    struct D4 r;
    for (int i = 0; i < 4; i++)
        r.d[i] = s + i;
    return r;
}
static struct F2 mk_f2(float x, float y) { struct F2 r = {x, y}; return r; }
static struct F3 mk_f3(float s) { struct F3 r = {s, s + 1, s + 2}; return r; }
static struct F4 mk_f4(float s) {
    struct F4 r;
    for (int i = 0; i < 4; i++)
        r.f[i] = s + (float)i;
    return r;
}
static struct MID mk_mid(int a, double d) { struct MID r = {a, d}; return r; }
static struct MFI mk_mfi(float f, int i) { struct MFI r = {f, i}; return r; }
static struct MDI mk_mdi(double d, long l) { struct MDI r = {d, l}; return r; }
static struct Nest mk_nest(int s) {
    struct Nest r;
    r.m = mk_mid(s, s * 0.5);
    r.f = mk_f2((float)s, 2.0f);
    r.c = (char)(s + 1);
    return r;
}
static struct Arr mk_arr(int s) {
    struct Arr r;
    for (int i = 0; i < 3; i++)
        r.a[i] = s + i;
    r.c = 'z';
    return r;
}
static struct ArrD mk_arrd(double s) {
    struct ArrD r;
    r.d[0] = s;
    r.d[1] = s * 2;
    r.f[0] = 0.5f;
    return r;
}
static struct Mixed mk_mixed(int s) {
    struct Mixed r;
    r.c = (char)s;
    r.s = (short)(s * 3);
    r.i = s * 5;
    r.l = (long)s * 7;
    r.f = 1.25f;
    r.d = s + 0.5;
    return r;
}
static struct Big mk_big(long s) {
    struct Big r;
    for (int i = 0; i < 8; i++)
        r.a[i] = s + i;
    return r;
}
static struct Pk mk_pk(char c, long l) { struct Pk r; r.c = c; r.l = l; return r; }
static struct PkD mk_pkd(char c, double d, int i) {
    struct PkD r;
    r.c = c;
    r.d = d;
    r.i = i;
    return r;
}
static union U1 mk_u1(int i) { union U1 u; u.i = i; return u; }
static union UD mk_ud(double d) { union UD u; u.d = d; return u; }
static union UC mk_uc(char c) {
    union UC u;
    u.s = 0;
    u.c[0] = c;
    u.c[4] = (char)(c + 1);
    return u;
}
static struct B3 mk_b3_10_20_30(void) {
    struct B3 j;
    j.b[0] = 10;
    j.b[1] = 20;
    j.b[2] = 30;
    return j;
}

static long sum_i1(struct I1 s) { return s.a; }
static long sum_i2(struct I2 s) { return s.a + s.b; }
static double sum_d2(struct D2 s) { return s.x + s.y; }
static double sum_d4(struct D4 s) { return s.d[0] + s.d[1] + s.d[2] + s.d[3]; }
static double sum_f2(struct F2 s) { return s.x + s.y; }
static double sum_f3(struct F3 s) { return s.x + s.y + s.z; }
static double sum_f4(struct F4 s) { return s.f[0] + s.f[1] + s.f[2] + s.f[3]; }
static double sum_mid(struct MID s) { return s.a + s.d; }
static double sum_mfi(struct MFI s) { return s.f + s.i; }
static double sum_mdi(struct MDI s) { return s.d + (double)s.l; }
static double sum_nest(struct Nest s) { return s.m.a + s.m.d + s.f.x + s.f.y + s.c; }
static long sum_arr(struct Arr s) { return s.a[0] + s.a[1] + s.a[2] + s.c; }
static double sum_arrd(struct ArrD s) { return s.d[0] + s.d[1] + s.f[0]; }
static double sum_mixed(struct Mixed s) {
    return s.c + s.s + s.i + (double)s.l + s.f + s.d;
}
static long sum_big(struct Big s) {
    long t = 0;
    for (int i = 0; i < 8; i++)
        t += s.a[i];
    return t;
}
static long sum_pk(struct Pk s) { return s.c + s.l; }
static double sum_pkd(struct PkD s) { return s.c + s.d + s.i; }
static long sum_u1(union U1 u) { return u.i; }
static double sum_ud(union UD u) { return u.d; }
static long sum_uc(union UC u) { return u.c[0] + u.c[4]; }

/* Construct, pass, consume each shape. */
static void check_shapes(void) {
    ASSERT(5, sum_i1(mk_i1(5)));
    ASSERT(21, sum_i2(mk_i2(7)));                  /* 7 + 14 */
    ASSERT_DBL(4.0, sum_d2(mk_d2(1.5, 2.5)));
    ASSERT_DBL(10.0, sum_d4(mk_d4(1.0)));          /* 1 + 2 + 3 + 4 */
    ASSERT_DBL(2.0, sum_f2(mk_f2(0.5f, 1.5f)));
    ASSERT_DBL(6.0, sum_f3(mk_f3(1.0f)));          /* 1 + 2 + 3 */
    ASSERT_DBL(10.0, sum_f4(mk_f4(1.0f)));         /* 1 + 2 + 3 + 4 */
    ASSERT_DBL(2.5, sum_mid(mk_mid(2, 0.5)));
    ASSERT_DBL(9.5, sum_mfi(mk_mfi(2.5f, 7)));
    ASSERT_DBL(100.25, sum_mdi(mk_mdi(0.25, 100)));
    ASSERT_DBL(13.5, sum_nest(mk_nest(3)));        /* 3 + 1.5 + 3 + 2 + 4 */
    ASSERT(134, sum_arr(mk_arr(3)));               /* 3 + 4 + 5 + 'z' */
    ASSERT_DBL(6.5, sum_arrd(mk_arrd(2.0)));       /* 2 + 4 + 0.5 */
    ASSERT_DBL(52.75, sum_mixed(mk_mixed(3)));     /* 3 + 9 + 15 + 21 + 1.25 + 3.5 */
    ASSERT(60, sum_big(mk_big(4)));                /* 4 + ... + 11 */
    ASSERT(1097, sum_pk(mk_pk('a', 1000)));        /* 97 + 1000 */
    ASSERT_DBL(3.5, sum_pkd(mk_pkd(1, 0.5, 2)));
    ASSERT(77, sum_u1(mk_u1(77)));
    ASSERT_DBL(2.5, sum_ud(mk_ud(2.5)));
    ASSERT(97 + 98, sum_uc(mk_uc('a')));
}

static void check_sizes(void) {
    check_1();
    check_2();
    check_3();
    check_4();
    check_7();
    check_8();
    check_12();
    check_16();
    check_17();
    check_24();
    check_32();
    check_64();
}

/* --- Argument positions ------------------------------------------------------ */

/* Ten INT-class structs: the 7th to 10th are on the stack. */
static long ten_i2(struct I2 a1, struct I2 a2, struct I2 a3, struct I2 a4, struct I2 a5,
                   struct I2 a6, struct I2 a7, struct I2 a8, struct I2 a9, struct I2 a10) {
    return a1.a * 1 + a2.a * 2 + a3.a * 3 + a4.a * 4 + a5.a * 5 + a6.a * 6 + a7.a * 7 +
           a8.a * 8 + a9.a * 9 + a10.a * 10 + a10.b;
}

/* Ten structs of every class, in order, one per argument position. */
static double mix10(struct MID a, struct D2 b, struct F2 c, struct I1 d, struct D4 e,
                    struct Pk f, struct MFI g, struct MDI h, struct F3 i, struct B3 j) {
    return a.a + a.d + b.x + b.y + c.x + c.y + d.a + e.d[0] + e.d[1] + e.d[2] + e.d[3] +
           f.c + (double)f.l + g.f + g.i + h.d + (double)h.l + i.x + i.y + i.z +
           j.b[0] + j.b[2];
}

/* Six integer registers used before the structs. */
static long after6(long a, long b, long c, long d, long e, long f, struct I2 s,
                   struct D2 t, struct F2 u) {
    return a + b + c + d + e + f + s.a + s.b + (long)(t.x + t.y) + (long)(u.x + u.y);
}

/* Eight integer registers used before a 3-byte and a 4-byte struct. */
static long after8(long a1, long a2, long a3, long a4, long a5, long a6, long a7,
                   long a8, struct B3 s, struct I1 i) {
    return a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8 + sum_3(s) + i.a;
}

/* Eight double registers used before a double pair and a float pair. */
static double after8d(double a1, double a2, double a3, double a4, double a5, double a6,
                      double a7, double a8, struct D2 s, struct F2 t) {
    return a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8 + s.x + s.y + t.x + t.y;
}

/* Structs interleaved with scalars of both classes. */
static double interleaved(struct I2 a, double b, struct MID c, long d, struct F2 e,
                          int f, struct D2 g) {
    return a.a + a.b + b + c.a + c.d + d + e.x + e.y + f + g.x + g.y;
}

static void check_positions(void) {
    ASSERT(385 + 20, ten_i2(mk_i2(1), mk_i2(2), mk_i2(3), mk_i2(4), mk_i2(5), mk_i2(6),
                            mk_i2(7), mk_i2(8), mk_i2(9), mk_i2(10)));
    /* 1.5 + 6 + 0.75 + 3 + 10 + 97 + 1000 + 9.5 + 100.25 + 6 + 40 */
    ASSERT_DBL(1274.0,
               mix10(mk_mid(1, 0.5), mk_d2(2.0, 4.0), mk_f2(0.25f, 0.5f), mk_i1(3),
                     mk_d4(1.0), mk_pk('a', 1000), mk_mfi(2.5f, 7), mk_mdi(0.25, 100),
                     mk_f3(1.0f), mk_b3_10_20_30()));
    ASSERT(58, after6(1, 2, 3, 4, 5, 6, mk_i2(10), mk_d2(1.5, 2.5), mk_f2(1.0f, 2.0f)));
    /* 36 + sum_3(mk_3(5)) + 9, with sum_3(mk_3(5)) = 35 + 76 + 123 */
    ASSERT(36 + 234 + 9, after8(1, 2, 3, 4, 5, 6, 7, 8, mk_3(5), mk_i1(9)));
    ASSERT_DBL(40.75, after8d(1, 2, 3, 4, 5, 6, 7, 8, mk_d2(1.5, 2.5), mk_f2(0.5f, 0.25f)));
    ASSERT_DBL(26.25, interleaved(mk_i2(4), 0.5, mk_mid(1, 0.5), 3, mk_f2(0.25f, 1.0f), 1,
                                  mk_d2(3.0, 4.0)));
}

/* --- Variadic callees ------------------------------------------------------- */

static long vsum_i2(int n, ...) {
    va_list ap;
    long s = 0;
    va_start(ap, n);
    for (int i = 0; i < n; i++) {
        struct I2 v = va_arg(ap, struct I2);
        s += v.a * 10 + v.b;
    }
    va_end(ap);
    return s;
}

static long vsum_b17(int n, ...) {
    va_list ap;
    long s = 0;
    va_start(ap, n);
    for (int i = 0; i < n; i++) {
        struct B17 v = va_arg(ap, struct B17);
        s += sum_17(v);
    }
    va_end(ap);
    return s;
}

static double vmix(int n, ...) {
    va_list ap;
    va_start(ap, n);
    int first = va_arg(ap, int);
    struct D2 d = va_arg(ap, struct D2);
    double last = va_arg(ap, double);
    va_end(ap);
    return first + d.x + d.y + last;
}

static void check_variadic(void) {
    ASSERT(36, vsum_i2(2, mk_i2(1), mk_i2(2)));           /* 12 + 24 */
    ASSERT(12 * 55, vsum_i2(10, mk_i2(1), mk_i2(2), mk_i2(3), mk_i2(4), mk_i2(5),
                            mk_i2(6), mk_i2(7), mk_i2(8), mk_i2(9), mk_i2(10)));
    ASSERT(sum_17(mk_17(1)) + sum_17(mk_17(2)), vsum_b17(2, mk_17(1), mk_17(2)));
    ASSERT_DBL(10.5, vmix(3, 7, mk_d2(1.0, 2.0), 0.5));
}

/* --- Results ---------------------------------------------------------------- */

static struct I2 twice_i2(struct I2 s) {
    struct I2 r;
    r.a = s.a * 2;
    r.b = s.b * 2;
    return r;
}

static struct I2 inc_i2(struct I2 s) {
    s.a++;
    return s;
}

static struct D2 ret_d2(double s) { return mk_d2(s, s * 2); }

static void check_results(void) {
    struct Holder h;
    memset(&h, 0, sizeof(h));
    h.tag = 9;
    h.v = mk_i2(3);
    h.d = ret_d2(1.5);
    h.u = mk_ud(2.5);
    ASSERT(9, h.tag);
    ASSERT(3, h.v.a);
    ASSERT(6, h.v.b);
    ASSERT_DBL(1.5, h.d.x);
    ASSERT_DBL(3.0, h.d.y);
    ASSERT_DBL(2.5, h.u.d);

    struct I2 arr[3];
    arr[1] = mk_i2(5);
    ASSERT(15, sum_i2(arr[1]));

    /* Chained calls, f(g(x)). */
    ASSERT(12, twice_i2(twice_i2(mk_i2(3))).a);
    ASSERT(24, twice_i2(twice_i2(mk_i2(3))).b);
    ASSERT(25, sum_i2(inc_i2(twice_i2(mk_i2(4)))));       /* {8,16} -> {9,16} */

    /* A struct result used directly as an argument. */
    ASSERT_DBL(3.0, sum_d2(ret_d2(1.0)));
    ASSERT_DBL(35.75, sum_mixed(mk_mixed(2)));            /* 2+6+10+14+1.25+2.5 */
}

/* --- Recursion -------------------------------------------------------------- */

static struct I2 rec_tail(struct I2 acc, int n) {
    if (n == 0)
        return acc;
    acc.a += n;
    return rec_tail(acc, n - 1);
}

static double rec_nontail(struct MID m, int n) {
    if (n == 0)
        return m.a;
    struct MID t = m;
    t.a++;
    return rec_nontail(t, n - 1) + m.d;
}

static void check_recursion(void) {
    ASSERT(10, rec_tail(mk_i2(0), 4).a);                  /* 4 + 3 + 2 + 1 */
    ASSERT_DBL(10.0, rec_nontail(mk_mid(1, 2.0), 3));    /* 4 + 2 + 2 + 2 */
}

/* --- Function pointers ------------------------------------------------------ */

static void check_fnptr(void) {
    struct I2 (*fp)(struct I2) = twice_i2;
    ASSERT(6, fp(mk_i2(3)).a);
    struct I2 (*tbl[2])(struct I2) = {twice_i2, inc_i2};
    ASSERT(8, tbl[0](mk_i2(4)).a);
    ASSERT(5, tbl[1](mk_i2(4)).a);
    struct D2 (*dfp)(double) = ret_d2;
    ASSERT_DBL(2.0, dfp(1.0).y);
}

/* --- Callees that modify their argument ------------------------------------- */

static struct I2 modify_i2(struct I2 s) {
    s.a = 99;
    s.b = 98;
    return s;
}

static long touch_arr(struct Arr a) {
    a.a[0] = 42;
    return a.a[0] + a.a[1];
}

static void check_modify(void) {
    struct I2 orig = mk_i2(7);
    struct I2 r = modify_i2(orig);
    ASSERT(7, orig.a);
    ASSERT(14, orig.b);
    ASSERT(99, r.a);
    ASSERT(98, r.b);

    struct Arr a = mk_arr(1);
    ASSERT(42 + 2, touch_arr(a));
    ASSERT(1, a.a[0]);

    struct B64 big = mk_64(2);
    struct B64 copy = inc_64(big);
    ASSERT(ref_sum(big.b, 64), sum_64(big));
    ASSERT(big.b[63] + 1, copy.b[63]);
}

/* --- Compound literals as arguments ----------------------------------------- */

static long total_i2(struct I2 s) { return s.a + s.b; }

static void check_literals(void) {
    ASSERT(7, total_i2((struct I2){3, 4}));
    ASSERT(36, vsum_i2(2, (struct I2){1, 2}, mk_i2(2)));  /* 12 + 24 */
    struct I2 arr[2] = {mk_i2(1), mk_i2(2)};
    ASSERT(9, total_i2(arr[0]) + total_i2(arr[1]));       /* 3 + 6 */
}

int main(void) {
    check_sizes();
    check_shapes();
    check_positions();
    check_variadic();
    check_results();
    check_recursion();
    check_fnptr();
    check_modify();
    check_literals();
    printf("OK\n");
    return 0;
}
