/* long double: arithmetic, conversions to and from integers and double,
 * comparisons, sizes. The runner skips this file on x86_64 Linux in normal
 * (andoc) mode because glibc's long double there is the x87 80-bit format;
 * --self-check still runs it with gcc. */
#include "test.h"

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

int main(void) {
    t_arith();
    t_conversions();
    t_compare();
    t_mixed();
    t_compound();
    t_arrays_and_args();
    t_calls();
    printf("OK\n");
    return 0;
}
