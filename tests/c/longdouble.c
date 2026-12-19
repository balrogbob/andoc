/* long double: arithmetic, conversions to and from integers and double,
 * comparisons, printf/strtold, sizes, calls, varargs, composites and static
 * data. On x86_64 Linux this is the x87 80-bit format; on aarch64 and on the
 * Android x86_64 target it is binary128. The checks are the same for both.
 */
#include <stdarg.h>
#include "test.h"

long double strtold(const char *s, char **end);

static volatile long double vone = 1.0L;
static volatile long double vzero = 0.0L;

static void t_arith(void) {
    long double a = 1.5L, b = 0.25L;
    ASSERT_DBL(1.75, (double)(a + b));
    ASSERT_DBL(1.25, (double)(a - b));
    ASSERT_DBL(0.375, (double)(a * b));
    ASSERT_DBL(6, (double)(a / b));
    ASSERT_DBL(-1.5, (double)-a);
    long double third = 1.0L / 3.0L;
    ASSERT_TRUE(third * 3.0L == 1.0L);
    ASSERT_TRUE(third > 0.33333333333333333L);
    ASSERT_TRUE(third < 0.33333333333333334L);
}

static void t_conversions(void) {
    ASSERT(3, (int)3.9L);
    ASSERT(-3, (int)-3.9L);
    ASSERT(4294967295L, (unsigned int)4294967295.0L);
    ASSERT_U(18446744073709551615ull, (unsigned long long)18446744073709551615.0L);
    ASSERT_DBL(18446744073709551616.0, (double)(long double)18446744073709551615ull);
    ASSERT_DBL(9007199254740993.0, (double)(9007199254740993.0L));
    ASSERT_DBL(0.5, (double)0.5L);
    ASSERT_DBL(0.1, (double)(long double)(double)0.1);
    long double big = 1.0L * 1000000000000000000L;
    ASSERT_DBL(1e18, (double)big);
    ASSERT(1, (long)(big / 1000000000000000000L) == 1);
    long long ll = (long long)(vone * 123456789012345LL);
    ASSERT(123456789012345LL, ll);
}

static void t_compare(void) {
    long double a = 2.0L, b = 3.0L;
    ASSERT(1, a < b);
    ASSERT(0, a == b);
    ASSERT(1, a != b);
    ASSERT(1, b >= 3.0L);
    ASSERT(1, -0.0L == vzero);
    ASSERT(1, (long double)1 == 1);
    long double inf = vone / vzero;
    ASSERT(1, inf > 1e300L);
    long double nan = vzero / vzero;
    ASSERT(0, nan == nan);
    ASSERT(1, nan != nan);
}

static void t_mixed(void) {
    int i = 7;
    float f = 0.5f;
    double d = 0.25;
    ASSERT_DBL(7.5, (double)(i + 0.5L));
    ASSERT_DBL(7.5, (double)((long double)i * 1.0L + f * 0.0L + 0.5L));
    ASSERT_DBL(0.75, (double)(f + d));
    ASSERT_DBL(0.5, (double)(long double)f);
    ASSERT(1, sizeof(long double) >= sizeof(double));
    ASSERT(1, _Alignof(long double) >= 8);
}

static void t_compound(void) {
    long double x = 10.0L;
    x += 0.5L;
    x *= 2.0L;
    ASSERT_DBL(21, (double)x);
    x /= 4;
    ASSERT_DBL(5.25, (double)x);
    x -= 0.25L;
    ASSERT_DBL(5, (double)x);
    x++;
    ASSERT_DBL(6, (double)x);
    int k = 9;
    k += 1.9L;
    ASSERT(10, k);
}

static void t_arrays_and_args(void) {
    long double arr[3] = { 1.0L, 2.0L, 4.0L };
    long double total = arr[0] + arr[1] + arr[2];
    ASSERT_DBL(7, (double)total);
    ASSERT_DBL(4, (double)arr[2]);
    ASSERT(3, (int)(sizeof arr / sizeof arr[0]));
}

static long double twice(long double v) { return v * 2; }

static void t_calls(void) {
    ASSERT_DBL(3.5, (double)twice(1.75L));
    long double r = twice(twice(0.5L));
    ASSERT_DBL(2, (double)r);
}

/* printf and strtold: long double varargs reach glibc on the stack. */
static void t_printf(void) {
    char buf[64];
    snprintf(buf, sizeof buf, "%Lf", 1.5L);
    ASSERT_STR("1.500000", buf);
    snprintf(buf, sizeof buf, "%Lg", 1e20L);
    ASSERT_STR("1e+20", buf);
    snprintf(buf, sizeof buf, "%.3Lf", 2.0L / 3.0L);
    ASSERT_STR("0.667", buf);
    snprintf(buf, sizeof buf, "%.19Lg", 1.0L / 3.0L);
    ASSERT_STR("0.3333333333333333333", buf);
    /* The hex mantissa and exponent spelling is the C library's choice. */
    snprintf(buf, sizeof buf, "%La", 1.0L);
    ASSERT_TRUE(buf[0] == '0' && buf[1] == 'x');
    snprintf(buf, sizeof buf, "%Lf %Lg", -vzero, vone / vzero);
    ASSERT_STR("-0.000000 inf", buf);
    snprintf(buf, sizeof buf, "%Lg", vzero / vzero);
    ASSERT_TRUE(buf[0] == 'n' || buf[1] == 'n' || buf[0] == '-');
    ASSERT_DBL(2.5, (double)strtold("2.5", 0));
    ASSERT_TRUE(strtold("-1e-300", 0) < 0);
    /* 0.1 has more precision as a long double than as a double, so it is
     * the smaller of the two. */
    ASSERT_TRUE(strtold("0.1", 0) < 0.1);
}

/* Unsigned 64-bit values and their round trips through long double. */
static void t_unsigned64(void) {
    unsigned long long big = 18446744073709551615ull;
    long double l = big;
    ASSERT_U(big, (unsigned long long)l);
    unsigned long long top = 9223372036854775808ull;   /* 2^63 */
    long double t = top;
    ASSERT_U(top, (unsigned long long)t);
    ASSERT_U(top + 1, (unsigned long long)(t + 1));
    ASSERT_DBL(9223372036854775808.0, (double)t);
    ASSERT_U(12345ull, (unsigned long long)(long double)12345ull);
    ASSERT(-7, (long)(-7.5L));
    ASSERT_TRUE((long double)(unsigned long long)(vone * 4000000000000000000.0L) == 4e18L);
}

/* Passing and returning, in and between the integer and FP arguments. */
struct LDS { long double v; };
struct LDI { long double v; int i; };

static long double pass_mix(int a, long double x, double d, long b,
                            long double y, float f, struct LDS s) {
    ASSERT(3, a);
    ASSERT_DBL(1.25, (double)x);
    ASSERT_DBL(0.5, d);
    ASSERT(-4, b);
    ASSERT_DBL(-2.75, (double)y);
    ASSERT_DBL(0.25, f);
    ASSERT_DBL(9.5, (double)s.v);
    return x + y + s.v + a;
}

static struct LDS mk_lds(long double v) {
    struct LDS r = { v * 2 };
    return r;
}

static struct LDI mk_ldi(long double v, int i) {
    struct LDI r = { v + 0.5L, i };
    return r;
}

static long double fact(int n) {
    return n <= 1 ? 1.0L : (long double)n * fact(n - 1);
}

static void t_pass_return(void) {
    struct LDS s = { 9.5L };
    ASSERT_DBL(11.0, (double)pass_mix(3, 1.25L, 0.5, -4, -2.75L, 0.25f, s));
    struct LDS r = mk_lds(0.75L);
    ASSERT_DBL(1.5, (double)r.v);
    struct LDI q = mk_ldi(2.0L, 7);
    ASSERT_DBL(2.5, (double)q.v);
    ASSERT(7, q.i);
    ASSERT_DBL(3628800.0, (double)fact(10));
}

/* A long double result that is ignored must still leave the x87 stack
 * balanced: 20 discarded calls, then ordinary arithmetic. */
static void t_discarded(void) {
    long double acc = 0;
    for (int i = 0; i < 20; i++) {
        mk_lds((long double)i);
        twice(1.0L);
        acc += (long double)i;
    }
    ASSERT_DBL(190, (double)acc);
    ASSERT_DBL(3.0, (double)(twice(1.0L) + twice(0.5L)));
}

/* Variadic: va_arg(ap, long double) reads a stack slot of 16 bytes. */
static long double sum_va(int n, ...) {
    va_list ap;
    va_start(ap, n);
    long double total = 0;
    for (int i = 0; i < n; i++) {
        total += va_arg(ap, long double);
        total += va_arg(ap, int);
        total += va_arg(ap, double);
    }
    va_end(ap);
    return total;
}

static void t_varargs(void) {
    ASSERT_DBL(21.5, (double)sum_va(2, 1.5L, 2, 3.0, 4.0L, 5, 6.0));
    ASSERT_DBL(0.5, (double)sum_va(1, 0.5L, 0, 0.0));
}

/* Static data, arrays and structs holding long double. */
static long double g_table[3] = { 1.5L, 2.5L, -3.25L };
static struct LDI g_struct = { 0.125L, 5 };
static long double g_quarter = 0.75L;
static const long double g_pi = 3.14159265358979323846L;

static void t_static_data(void) {
    ASSERT_DBL(0.75, (double)(g_table[0] * 0.5L));
    ASSERT_DBL(-3.25, (double)g_table[2]);
    ASSERT_DBL(0.125, (double)g_struct.v);
    ASSERT(5, g_struct.i);
    ASSERT_TRUE(g_quarter * 4.0L == 3.0L);
    ASSERT_TRUE(g_pi > 3.14159L && g_pi < 3.1416L);
    struct LDI local = g_struct;
    local.v *= 8;
    ASSERT_DBL(1.0, (double)local.v);
    long double arr[2][2] = { { 1.0L, 2.0L }, { 3.0L, 4.0L } };
    ASSERT_DBL(10.0, (double)(arr[0][0] + arr[0][1] + arr[1][0] + arr[1][1]));
    ASSERT(16, (int)sizeof(long double));
    ASSERT(16, (int)_Alignof(long double));
    ASSERT(16, (int)sizeof(struct LDS));
}

int main(void) {
    t_arith();
    t_conversions();
    t_compare();
    t_mixed();
    t_compound();
    t_arrays_and_args();
    t_calls();
    t_printf();
    t_unsigned64();
    t_pass_return();
    t_discarded();
    t_varargs();
    t_static_data();
    printf("OK\n");
    return 0;
}
