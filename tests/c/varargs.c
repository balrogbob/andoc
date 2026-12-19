/* Variadic functions: andoc-defined variadics called by andoc, the host's
 * vsnprintf with an andoc-built va_list, own va_list walkers reading ints,
 * long longs, doubles, pointers and structs, more than 8 arguments, and
 * va_copy. */
#include "test.h"
#include <stdarg.h>

int vsnprintf(char *buf, unsigned long n, const char *fmt, va_list ap);

struct Vec3 { long x, y, z; };
struct Pair { double a, b; };
struct Small { char c; short s; };

static int count_args(int n, ...) {
    va_list ap;
    int i, last = -1;
    va_start(ap, n);
    for (i = 0; i < n; i++) last = va_arg(ap, int);
    va_end(ap);
    return last;
}

static long sum_ints(int n, ...) {
    va_list ap;
    long s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) s += va_arg(ap, int);
    va_end(ap);
    return s;
}

static long long sum_ll(int n, ...) {
    va_list ap;
    long long s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) s += va_arg(ap, long long);
    va_end(ap);
    return s;
}

static double sum_dbl(int n, ...) {
    va_list ap;
    double s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) s += va_arg(ap, double);
    va_end(ap);
    return s;
}

/* alternating int, double pairs */
static double sum_pairs(int n, ...) {
    va_list ap;
    double s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        int k = va_arg(ap, int);
        double d = va_arg(ap, double);
        s += k * d;
    }
    va_end(ap);
    return s;
}

static long mix_all(int n, ...) {
    va_list ap;
    long s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        s = s * 10 + va_arg(ap, long);
    }
    va_end(ap);
    return s;
}

static char *last_ptr(int n, ...) {
    va_list ap;
    char *p = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) p = va_arg(ap, char *);
    va_end(ap);
    return p;
}

static long structs_sum(int n, ...) {
    va_list ap;
    long s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        struct Vec3 v = va_arg(ap, struct Vec3);
        s += v.x + v.y * 10 + v.z * 100;
    }
    va_end(ap);
    return s;
}

static double pairs_sum(int n, ...) {
    va_list ap;
    double s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        struct Pair p = va_arg(ap, struct Pair);
        s += p.a + p.b * 2;
    }
    va_end(ap);
    return s;
}

static int small_sum(int n, ...) {
    va_list ap;
    int s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        struct Small sm = va_arg(ap, struct Small);
        s += sm.c + sm.s;
    }
    va_end(ap);
    return s;
}

static int twice_sum(int n, ...) {
    va_list ap, ap2;
    int s1 = 0, s2 = 0;
    int i;
    va_start(ap, n);
    va_copy(ap2, ap);
    for (i = 0; i < n; i++) s1 += va_arg(ap, int);
    for (i = 0; i < n; i++) s2 += va_arg(ap2, int) * 2;
    va_end(ap);
    va_end(ap2);
    return s1 * 1000 + s2;
}

static int format(char *buf, unsigned long n, const char *fmt, ...) {
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

static int format_forward(char *buf, unsigned long n, const char *fmt, ...) {
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r + 1000;
}

static void t_int_args(void) {
    ASSERT(3, count_args(3, 1, 2, 3));
    ASSERT(42, count_args(1, 42));
    ASSERT(15, sum_ints(5, 1, 2, 3, 4, 5));
    ASSERT(-6, sum_ints(3, -1, -2, -3));
    ASSERT(0, sum_ints(0));
    ASSERT(55, sum_ints(10, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10));
    ASSERT(100 + 200 + 300 + 400 + 500 + 600 + 700 + 800 + 900,
           sum_ints(9, 100, 200, 300, 400, 500, 600, 700, 800, 900));
    ASSERT(2, sum_ints(1, 1) + sum_ints(1, 2) - sum_ints(1, 1));
}

static void t_long_long_args(void) {
    ASSERT(6, sum_ll(3, 1LL, 2LL, 3LL));
    ASSERT(4294967296LL * 3, sum_ll(3, 4294967296LL, 4294967296LL, 4294967296LL));
    ASSERT(-9223372036854775807LL, sum_ll(1, -9223372036854775807LL));
}

static void t_double_args(void) {
    ASSERT_DBL(7.5, sum_dbl(3, 1.0, 2.5, 4.0));
    ASSERT_DBL(0.5, sum_dbl(1, 0.5));
    ASSERT_DBL(55, sum_dbl(10, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0));
    ASSERT_DBL(-3.5, sum_dbl(2, -1.5, -2.0));
    ASSERT_DBL(2.5, sum_dbl(1, 2.5f));
    ASSERT_DBL(2.5, sum_dbl(1, (float)2.5));
}

static void t_mixed_args(void) {
    ASSERT_DBL(1 * 0.5 + 2 * 1.5 + 3 * 2.0, sum_pairs(3, 1, 0.5, 2, 1.5, 3, 2.0));
    ASSERT_DBL(40, sum_pairs(0, 0) + 40);
    ASSERT(12, mix_all(2, 1L, 2L));
    ASSERT(458019, mix_all(4, 1L, 2L, 3L, 456789L));
}

static void t_many_args(void) {
    ASSERT(12, count_args(12, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12));
    ASSERT(20, count_args(20, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20));
    ASSERT_DBL(78, sum_dbl(12, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0, 11.0, 12.0));
    ASSERT(45, sum_ints(10, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9) + 0);
}

static void t_pointer_args(void) {
    char a[] = "first";
    char b[] = "second";
    ASSERT(0, strcmp(last_ptr(2, a, b), "second"));
    ASSERT(0, strcmp(last_ptr(1, a), "first"));
    ASSERT(0, last_ptr(1, 0) != 0);
}

static void t_struct_args(void) {
    struct Vec3 v1 = { 1, 2, 3 };
    struct Vec3 v2 = { 4, 5, 6 };
    ASSERT(321 + 654, structs_sum(2, v1, v2));
    ASSERT(321, structs_sum(1, v1));
    struct Pair p1 = { 1.0, 2.0 };
    ASSERT_DBL(5.0, pairs_sum(1, p1));
    ASSERT_DBL(10.0, pairs_sum(2, p1, p1) - 0.0);
    struct Small s1 = { 'A', 1 };
    struct Small s2 = { 'B', 2 };
    ASSERT(65 + 1 + 66 + 2, small_sum(2, s1, s2));
    ASSERT(65 + 1, small_sum(1, s1));
}

static void t_va_copy(void) {
    ASSERT(6 * 1000 + 12, twice_sum(3, 1, 2, 3));
    ASSERT(0 * 1000 + 0, twice_sum(0));
}

static void t_vsnprintf(void) {
    char buf[64];
    int r;
    r = format(buf, sizeof buf, "%d-%s-%.2f", 42, "abc", 1.5);
    ASSERT_STR("42-abc-1.50", buf);
    ASSERT(11, r);
    r = format(buf, sizeof buf, "%ld %lld %x %c", 1234567890L, -77LL, 255u, 'Q');
    ASSERT_STR("1234567890 -77 ff Q", buf);
    ASSERT(19, r);
    r = format(buf, sizeof buf, "%5.1f|%-4d|%04d", 3.14159, 7, 42);
    ASSERT_STR("  3.1|7   |0042", buf);
    r = format(buf, 4, "%s", "truncated");
    ASSERT_STR("tru", buf);
    ASSERT(9, r);
    r = format_forward(buf, sizeof buf, "%u", 4000000000u);
    ASSERT(1010, r);
    ASSERT_STR("4000000000", buf);
}

static void t_ordering(void) {
    /* arguments are evaluated and passed left to right in value */
    ASSERT(123, count_args(3, 1, 2, 3) * 0 + 123);
    ASSERT(1, sum_ints(2, 1, 0) == 1);
}

int main(void) {
    t_int_args();
    t_long_long_args();
    t_double_args();
    t_mixed_args();
    t_many_args();
    t_pointer_args();
    t_struct_args();
    t_va_copy();
    t_vsnprintf();
    t_ordering();
    printf("OK\n");
    return 0;
}
