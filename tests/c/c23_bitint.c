/* _BitInt(N): types, conversions, literals, constant expressions and places
 * a value can live in. The arithmetic is tested by tests/bitint. */
#include <stdarg.h>
#include <stdckdint.h>
#include <stddef.h>
#include "test.h"

#define SAME(T, e) _Generic((e), T: 1, default: 0)
typedef unsigned _BitInt(200) u200;
typedef _BitInt(200) s200;
typedef _BitInt(7) s7;
typedef unsigned _BitInt(7) u7;
typedef _BitInt(37) s37;

/* --- Types --- */
_Static_assert(SAME(_BitInt(7), (s7)1 + (s7)1), "no promotion");
_Static_assert(SAME(_BitInt(7), -(s7)1) && SAME(_BitInt(7), ~(s7)1), "no promotion");
_Static_assert(SAME(_BitInt(7), (s7)1 << 200 - 197), "type of a shift");
_Static_assert(SAME(int, 1 << (s200)3), "type of a shift");
_Static_assert(SAME(int, (s7)1 + 1), "the wider one");
_Static_assert(SAME(_BitInt(37), (s37)1 + 1u), "the wider one, signed");
_Static_assert(SAME(unsigned _BitInt(7), (s7)1 + (u7)1), "same width");
_Static_assert(SAME(int, (_BitInt(32))1 + 1), "int beats _BitInt(32)");
_Static_assert(SAME(unsigned, (unsigned _BitInt(32))1 + 1), "same width, unsigned");
_Static_assert(SAME(unsigned, (_BitInt(32))1 + 1u), "same width, unsigned");
_Static_assert(SAME(long long, (_BitInt(64))1 + 1LL), "same width");
_Static_assert(SAME(unsigned _BitInt(200), (s200)1 + (u200)1), "same width");
_Static_assert(SAME(_BitInt(200), (s200)1 + 1ULL), "the wider one");
_Static_assert(SAME(double, (s200)1 + 1.0) && SAME(float, (s7)1 * 1.0f), "floating");
_Static_assert(SAME(_BitInt(200), 1 ? (s200)1 : (s7)1), "?:");
_Static_assert(SAME(int, (s200)1 < (s200)2) && SAME(int, !(s200)1), "comparisons");
_Static_assert(!SAME(int, (_BitInt(32))1) && !SAME(signed char, (_BitInt(8))1), "distinct types");
_Static_assert(!SAME(_BitInt(8), (_BitInt(9))1), "distinct types");
_Static_assert(SAME(_BitInt(7), (signed _BitInt(7))1), "signed is the default");
_Static_assert(sizeof(unsigned _BitInt(1)) == 1 && sizeof(_BitInt(8)) == 1 && sizeof(_BitInt(9)) == 2 &&
               sizeof(_BitInt(17)) == 4 && sizeof(_BitInt(33)) == 8 && sizeof(_BitInt(64)) == 8, "sizes");
#ifdef __aarch64__
_Static_assert(sizeof(_BitInt(65)) == 16 && _Alignof(_BitInt(65)) == 16 && sizeof(_BitInt(129)) == 32, "sizes");
#else
_Static_assert(sizeof(_BitInt(65)) == 16 && _Alignof(_BitInt(65)) == 8 && sizeof(_BitInt(129)) == 24, "sizes");
#endif
_Static_assert(__BITINT_MAXWIDTH__ >= 64, "the limit");
unsigned _BitInt(__BITINT_MAXWIDTH__) huge;
_Static_assert(sizeof huge == 8192, "the widest type");
extern _BitInt(12) redeclared;
extern signed _BitInt(4 * 3) redeclared;
_BitInt(12) redeclared = -5;

/* --- Literals --- */
_Static_assert(SAME(_BitInt(2), 0wb) && SAME(_BitInt(2), 1wb) && SAME(_BitInt(3), 2wb) &&
               SAME(_BitInt(3), 3WB) && SAME(_BitInt(4), 4wb), "signed literals");
_Static_assert(SAME(unsigned _BitInt(1), 0uwb) && SAME(unsigned _BitInt(1), 1wbu) &&
               SAME(unsigned _BitInt(2), 3UWB) && SAME(unsigned _BitInt(3), 4WBu), "unsigned literals");
_Static_assert(SAME(_BitInt(5), 0xFwb) && SAME(_BitInt(9), 0xFFwb) && SAME(_BitInt(7), 077wb) &&
               SAME(_BitInt(4), 0b111wb) && SAME(_BitInt(8), 100wb), "bases");
_Static_assert(SAME(_BitInt(66), 0x10000000000000000wb), "wide");
_Static_assert(SAME(unsigned _BitInt(65), 18446744073709551616uwb), "wide");
_Static_assert(SAME(_BitInt(3), -3wb) && SAME(_BitInt(3), -3wb - 1wb), "a minus sign is an operator");
_Static_assert(100000000000000000000000000000000000000000wb / 10000000000000000000000wb ==
               10000000000000000000wb, "wide decimal");

/* --- Constant expressions --- */
_Static_assert((u200)-1 >> 199 == 1 && (u200)-1 == ~(u200)0, "wrap");
_Static_assert((u7)200 == 72 && (s7)200 == -56 && (s7)64 == -64, "narrowing");
_Static_assert((u7)100 + (u7)100 == 72, "unsigned arithmetic wraps");
_Static_assert((int)(s200)-5.75 == -5 && (s200)1e30 / 1000000 == (s200)1e30 / 1000000, "from floating");
_Static_assert((double)((s200)1 << 100) == 0x1p100 && (float)-(s200)7 == -7.0f, "to floating");
_Static_assert((_Bool)((u200)1 << 150) && !(_Bool)(s200)0, "to bool");
_Static_assert((s200)-7 / 2 == -3 && (s200)-7 % 2 == -1 && (s200)-7 >> 1 == -4, "signed");
_Static_assert((unsigned long long)(((u200)0xabcdef << 100) >> 96) == 0xabcdef0ull, "shifts");
enum { FROM_BITINT = (int)((s200)1 << 5), PLAIN = 12wb };
_Static_assert(FROM_BITINT == 32 && PLAIN == 12, "enumerators");
char array_size[17uwb];
_Static_assert(sizeof array_size == 17, "array size");
struct bits { int f : 5wb; };

static u200 st_wide = ((u200)0x123456789abcdef << 132) + 9;
static s200 st_neg = -12345678901234567890123456789wb;
static s7 st_small[] = {-64, 63, [4] = 5};
static struct { char c; s200 v; s7 w; } st_struct = {1, -2, -3};
static double st_double = (double)(((s200)1 << 180) + 1);
static u200 st_array[3] = {[1] = 7, 8};
static u200 *st_ptr = &st_array[2];

#if __STDC_VERSION__ >= 202311L
constexpr u200 CE = ((u200)1 << 170) | 5;
constexpr s7 CE7 = -64;
_Static_assert(CE >> 170 == 1 && (int)CE == 5 && CE7 == -64, "constexpr");
static u200 from_ce = CE + 1;

/* parts of constexpr aggregates */
constexpr struct agg {
    char c;
    s200 w;
    s7 n;
    u200 f : 131;
    s200 g : 90;
    u7 h : 5;
    __int128 i;
    u200 a[3];
} AGG = {1, -((s200)1 << 180), -7, ((u200)1 << 130) + 3, -9, 31, (__int128)-1 << 90, {[1] = (u200)5 << 190, 6}};
_Static_assert(AGG.w == -((s200)1 << 180) && AGG.n == -7 && AGG.h == 31, "constexpr members");
_Static_assert(AGG.f == ((u200)1 << 130) + 3 && AGG.g == -9 && AGG.g < 0, "constexpr bit-fields");
_Static_assert(AGG.i >> 90 == -1 && AGG.a[1] >> 190 == 5 && AGG.a[2] == 6 && !AGG.a[0], "constexpr elements");
static double from_agg = (double)AGG.w;
static s200 copy_agg[2] = {AGG.g, AGG.i};

/* auto, enumerations, null pointer constants */
constexpr auto AUTO = 200uwb;
_Static_assert(_Generic(&AUTO, const unsigned _BitInt(8) *: 1), "auto takes the type of the literal");
enum wide_val : unsigned long long { BIG = 0xFFFFFFFFFFFFFFFFuwb, NEXT = (_BitInt(300))7 };
_Static_assert(BIG == 0xFFFFFFFFFFFFFFFFuwb && NEXT == 7, "enumerators");
_Static_assert(_Generic((s7)0, int: 0, signed char: 0, enum wide_val: 0, s7: 1), "_Generic");
enum truth : bool { NO, YES };
static int *null1 = 0wb;
static int *null2 = (u200)0;
_Static_assert(_Generic(1 ? 0uwb : (int *)0, int *: 1), "a null pointer constant");
_Static_assert(SAME(_BitInt(8), (typeof(8wb * (_BitInt(8))1))0), "typeof");
#endif

static void t_static(void) {
    ASSERT(1, st_wide >> 132 == 0x123456789abcdef);
    ASSERT(9, st_wide);
    ASSERT(1, st_neg + 12345678901234567890123456789wb == 0);
    ASSERT(-64, st_small[0]);
    ASSERT(63, st_small[1]);
    ASSERT(5, st_small[4]);
    ASSERT(-2, st_struct.v);
    ASSERT(-3, st_struct.w);
    ASSERT_DBL(0x1p180, st_double);
    ASSERT(8, *st_ptr);
    ASSERT(-5, redeclared);
#if __STDC_VERSION__ >= 202311L
    ASSERT(6, from_ce);
    ASSERT(1, from_ce >> 170 == 1);
    ASSERT_DBL(-0x1p180, from_agg);
    ASSERT(-9, copy_agg[0]);
    ASSERT(1, copy_agg[1] == -((s200)1 << 90));
    ASSERT(1, !null1 && !null2);
    const struct agg *p = &AGG;
    ASSERT(1, p->f == AGG.f && p->g == AGG.g && p->w == AGG.w && p->i == AGG.i && p->a[1] == AGG.a[1]);
    volatile s200 v = (s200)1 << 150;
    enum truth t = v;
    ASSERT(YES, t);
    t = (enum truth)(v - v);
    ASSERT(NO, t);
    t = YES;
    v += t;
    ASSERT(1, v & 1);
    auto a = v * 2;
    ASSERT(1, SAME(s200, a) && a == v + v);
    auto b = (s7)3;
    ASSERT(1, SAME(s7, b));
    ASSERT(1, (typeof(b))(b << 5) == -32);
#endif
}

/* --- Conversions at run time --- */
enum small { S0, S1, S9 = 9 };
enum neg { N1 = -1 };
static void t_convert(void) {
    volatile long long ll = -5;
    volatile unsigned long long ull = ~0ull;
    s200 a = ll;
    u200 b = ull, c = (u200)ll;
    ASSERT(-5, a);
    ASSERT(1, b == 0xffffffffffffffffuwb);
    ASSERT(1, c == (u200)0 - 5);
    ASSERT(1, a == -5 && a < 0 && c > 0);
    s7 s = (s7)ll;
    u7 u = (u7)ll;
    ASSERT(-5, s);
    ASSERT(123, u);
    s = 63;
    s++;
    u = 127;
    u++;
    ASSERT(0, u);
    u--;
    ASSERT(127, u);
    enum small e = S9;
    enum neg n = N1;
    a = e;
    ASSERT(9, a);
    a = n;
    ASSERT(-1, a);
    e = (enum small)(s200)1;
    ASSERT(S1, e);
    _Bool t = (u200)1 << 199;
    ASSERT(1, t);
    a = t;
    ASSERT(1, a);
    int x;
    int *p = &x;
    s200 pi = (s200)(unsigned long long)p;
    ASSERT(1, (int *)(unsigned long long)pi == p);
    u200 pw = (u200)(size_t)p;
    ASSERT(1, (void *)(size_t)pw == (void *)p);
    volatile double d = -1e40;
    a = (s200)d;
    ASSERT_DBL(-1e40, (double)a);
    volatile float f = 0x1.8p60f;
    b = (u200)f;
    ASSERT(1, b == (u200)3 << 59);
    volatile long double ld = 12345.0L;
    b = (u200)ld;
    ASSERT(12345, b);
    ASSERT(1, (long double)(b << 100) == 12345.0L * 0x1p100L);
    /* ties round to even, and anything below a tie counts */
    b = ((u200)1 << 53) + 1;
    ASSERT_DBL(0x1p53, (double)b);
    b = (((u200)1 << 53) + 1) << 90;
    ASSERT_DBL(0x1p143, (double)b);
    b += 1;
    ASSERT_DBL(0x1.0000000000001p143 , (double)b);
    __int128 i = (__int128)-3 << 70;
    a = i;
    ASSERT(1, a == -((s200)3 << 70));
    ASSERT(1, (__int128)a == i);
    ASSERT(1, (unsigned __int128)a == (unsigned __int128)i);
    /* the indexes and counts of ordinary operators */
    int arr[4] = {10, 11, 12, 13};
    s200 ix = 2;
    s7 is = 3;
    ASSERT(12, arr[ix]);
    ASSERT(13, *(arr + is));
    ASSERT(8, 1 << (is));
    ASSERT(4, 1 << ix);
    ASSERT(1, &arr[3] - ix == &arr[1]);
}

/* --- Statements --- */
static int sw_wide(u200 v) {
    switch (v) {
    case 0: return 1;
    case 5 ... 9: return 2;
    case (u200)1 << 150: return 3;
    case ((u200)1 << 150) + 1 ... ((u200)1 << 151): return 4;
    case 12345678901234567890123456789012345uwb: return 5;
    default: return 6;
    }
}
static int sw_small(s7 v) {
    switch (v) {
    case -64: return 1;
    case 63: return 2;
    case -3 ... 3: return 3;
    }
    return 4;
}
static void t_statements(void) {
    ASSERT(1, sw_wide(0));
    ASSERT(2, sw_wide(5));
    ASSERT(2, sw_wide(9));
    ASSERT(6, sw_wide(10));
    ASSERT(3, sw_wide((u200)1 << 150));
    ASSERT(4, sw_wide(((u200)1 << 150) + 1));
    ASSERT(4, sw_wide((u200)1 << 151));
    ASSERT(6, sw_wide(((u200)1 << 151) + 1));
    ASSERT(6, sw_wide(((u200)1 << 192) + 5));
    ASSERT(5, sw_wide(12345678901234567890123456789012345uwb));
    ASSERT(1, sw_small(-64));
    ASSERT(2, sw_small(63));
    ASSERT(3, sw_small(-1));
    ASSERT(4, sw_small(4));
    int n = 0;
    for (u200 i = (u200)1 << 190; i; i >>= 1)
        n++;
    ASSERT(191, n);
    n = 0;
    for (s200 i = -3; i <= 3; i++)
        n += (int)i * (int)i;
    ASSERT(28, n);
    u200 w = 10;
    while (w--)
        n++;
    ASSERT(38, n);
    ASSERT(1, w == (u200)-1);
    if (w && !(w + 1) && (w > 5 || n / 0))
        n = 1;
    ASSERT(1, n);
    ASSERT(1, (w ? 1wb : 0wb));
    ASSERT(7, ({ u200 k = 7; k; }));
}

/* --- Side effects happen once --- */
static int calls;
static u200 mem[3];
static u200 *once(void) { calls++; return &mem[1]; }
static u200 next(void) { return ++calls; }
static void t_effects(void) {
    mem[1] = 40;
    *once() += 2;
    ASSERT(42, mem[1]);
    ASSERT(1, calls);
    ASSERT(42, (*once())++);
    ASSERT(44, ++*once());
    ASSERT(3, calls);
    calls = 0;
    u200 r = next() * next() + next();
    ASSERT(5, r);
    ASSERT(1, next() < next());
    ASSERT(5, calls);
    u200 a[4] = {1, 2, 3, 4};
    int i = 0;
    a[i++] <<= 100;
    ASSERT(1, i);
    ASSERT(1, a[0] >> 100);
    a[1] = a[2] = a[3];
    ASSERT(4, a[1]);
    a[1] = a[1] * a[1] - a[1];
    ASSERT(12, a[1]);
    a[1] -= a[1];
    ASSERT(0, a[1]);
    r = 7;
    r = r / (r = 3, r - 1) ;
    (void)r;
    volatile u200 v = 5;
    v *= v;
    ASSERT(25, v);
    ASSERT(0, a[0] == a[3]);
}

/* --- Bit-fields --- */
struct fields {
    unsigned a : 3;
    s200 b : 130;
    u200 c : 65;
    s7 d : 4;
    u7 e : 7;
    s37 f : 33;
    unsigned g : 2;
};
static struct fields st_fields = {5, -9, ((u200)1 << 64) | 3, -8, 127, -4294967296, 3};
static void check_fields(struct fields *p) {
    ASSERT(5, p->a);
    ASSERT(-9, p->b);
    ASSERT(1, p->c >> 64);
    ASSERT(3, p->c);
    ASSERT(-8, p->d);
    ASSERT(127, p->e);
    ASSERT(1, p->f == -4294967296);
    ASSERT(3, p->g);
}
static void t_fields(void) {
    check_fields(&st_fields);
    struct fields s = {5, -9, ((u200)1 << 64) | 3, -8, 127, -4294967296, 3};
    check_fields(&s);
    s200 v = (s.b = (s200)1 << 129);          /* the value stored, not the one given */
    ASSERT(1, v == -((s200)1 << 129));
    s.b = 5;
    s.b -= 14;
    s.e++;
    ASSERT(0, s.e);
    s.e--;
    s.c++;
    ASSERT(1, s.c-- == (((u200)1 << 64) | 4));
    check_fields(&s);
    ASSERT(1, SAME(_BitInt(200), s.b + 0wb));  /* a bit-field keeps its type */
    ASSERT(1, SAME(_BitInt(7), s.d + 0wb));
    struct fields t = s;
    check_fields(&t);
}

/* --- Calls --- */
static u200 fw(u200 a, s7 b, s200 c, double d, u7 e) { return a + (u200)b + (u200)c + (u200)d + e; }
static s7 fs(s7 a, s7 b) { return a ^ b; }
static u200 rec(u200 n) { return n ? n * rec(n - 1) : 1; }
struct pair { u200 x; s7 y; };
static struct pair swap(struct pair p, int k) { p.x += k; p.y = -p.y; return p; }
static s200 vsum(int n, ...) {
    va_list ap;
    va_start(ap, n);
    s200 r = 0;
    while (n--) {
        r += va_arg(ap, s200);
        r += va_arg(ap, s7);
        r += va_arg(ap, int);
        r += va_arg(ap, s37);
    }
    va_end(ap);
    return r;
}
#if __STDC_VERSION__ < 202311L
static int kr(a, b) s7 a; s200 b; { return (int)a + (int)b; }
#else
static int kr(s7 a, s200 b) { return (int)a + (int)b; }
#endif
static u200 (*fp)(u200) = rec;
static void t_calls(void) {
    ASSERT(121, fw(100, -1, -2, 20.5, 4));
    ASSERT(-2, fs(1, -1));
    ASSERT(1, rec(40) == 815915283247897734345611269596115894272000000000uwb);
    ASSERT(120, fp(5));
    struct pair p = swap((struct pair){10, 3}, 5);
    ASSERT(15, p.x);
    ASSERT(-3, p.y);
    ASSERT(20, vsum(2, (s200)1, (s7)2, 3, (s37)4, (s200)-1, (s7)-2, 3, (s37)10));
    ASSERT(-7, kr((s7)-3, (s200)-4));
}

/* --- Checked arithmetic --- */
static void t_checked(void) {
    s7 r;
    ASSERT(0, ckd_add(&r, 60, 3));
    ASSERT(63, r);
    ASSERT(1, ckd_add(&r, 60, 4));
    ASSERT(-64, r);
    u7 u;
    ASSERT(1, ckd_sub(&u, 1, 2));
    ASSERT(127, u);
    ASSERT(1, ckd_mul(&u, (s200)1 << 100, 3));
    ASSERT(0, u);
    int i;
    ASSERT(0, ckd_mul(&i, (s200)-3, (u7)100));
    ASSERT(-300, i);
    ASSERT(1, ckd_add(&i, (_BitInt(33))2147483647, 1));
    ASSERT(-2147483648LL, i);
    u200 w;
    ASSERT(1, ckd_sub(&w, 0, 1));
    ASSERT(1, w == (u200)-1);
    ASSERT(0, ckd_mul(&w, (u200)1 << 100, (u200)1 << 99));
    ASSERT(1, w >> 199);
    ASSERT(1, ckd_mul(&w, (u200)1 << 100, (u200)1 << 100));
    ASSERT(1, w == 0);
    ASSERT(1, ckd_add(&w, (u200)-1, (s200)5));
    ASSERT(4, w);
    s200 s;
    ASSERT(1, ckd_add(&s, (u200)-1, (s200)5));
    ASSERT(0, ckd_sub(&s, (u200)-1, (u200)-1));
    unsigned long long ull;
    ASSERT(0, ckd_add(&ull, 0xffffffffffffffffuwb, 0));
    ASSERT(1, ckd_add(&ull, 0xffffffffffffffffuwb, 1));
}

/* --- Atomics up to 64 bits --- */
static void t_atomic(void) {
    _Atomic s7 a = 60;
    a += 3;
    ASSERT(63, a);
    ASSERT(63, a--);
    ASSERT(62, a);
    _Atomic unsigned _BitInt(37) b = 0;
    --b;
    ASSERT(0x1fffffffff, b);
    b += 2;
    ASSERT(1, b);
}

static void t_vla(int n) {
    u200 v[n];
    for (int i = 0; i < n; i++)
        v[i] = (u200)i << (i * 20);
    u200 *p = v + n - 1;
    ASSERT(1, *p-- == (u200)(n - 1) << ((n - 1) * 20));
    ASSERT(n - 2, p - v);
    int m[(s7)n];
    ASSERT(n * 4, sizeof m);
}

static void t_huge(void) {
    static unsigned _BitInt(__BITINT_MAXWIDTH__) q;
    huge = 1;
    huge <<= __BITINT_MAXWIDTH__ - 1;
    ASSERT(1, huge >> (__BITINT_MAXWIDTH__ - 1));
    huge--;
    q = huge / 1000003;
    ASSERT(1, q * 1000003 + huge % 1000003 == huge);
}

int main(void) {
    t_static();
    t_convert();
    t_statements();
    t_effects();
    t_fields();
    t_calls();
    t_checked();
    t_atomic();
    t_vla(5);
    t_huge();
    printf("OK\n");
    return 0;
}
