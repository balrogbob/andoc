/* Overflow-checking builtins and their C23 wrappers (<stdckdint.h>), clrsb,
 * and __builtin_unreachable, in the forms the IR lowers: all three operations
 * on int/unsigned/long/unsigned long/long long, mixed narrower operands,
 * edge values, results used in conditions, and an exhaustive switch.
 * Some combinations (narrow result types, signed operand with unsigned
 * result) are left to the direct backends; they are checked here too. */
#include "test.h"
#include <stdckdint.h>

#define INT_MAX_ 2147483647
#define INT_MIN_ (-2147483647 - 1)
#define UINT_MAX_ 4294967295U
#define LONG_MAX_ 9223372036854775807L
#define LONG_MIN_ (-9223372036854775807L - 1)
#define ULONG_MAX_ 18446744073709551615UL
#define LLONG_MAX_ 9223372036854775807LL
#define LLONG_MIN_ (-9223372036854775807LL - 1)

/* Kept out of line with runtime operands so the checks are not folded. */
static int add_s(int a, int b, int *r) { return __builtin_add_overflow(a, b, r); }
static int sub_s(int a, int b, int *r) { return __builtin_sub_overflow(a, b, r); }
static int mul_s(int a, int b, int *r) { return __builtin_mul_overflow(a, b, r); }
static int add_u(unsigned a, unsigned b, unsigned *r) { return __builtin_add_overflow(a, b, r); }
static int sub_u(unsigned a, unsigned b, unsigned *r) { return __builtin_sub_overflow(a, b, r); }
static int mul_u(unsigned a, unsigned b, unsigned *r) { return __builtin_mul_overflow(a, b, r); }
static int add_l(long a, long b, long *r) { return __builtin_add_overflow(a, b, r); }
static int sub_l(long a, long b, long *r) { return __builtin_sub_overflow(a, b, r); }
static int mul_l(long a, long b, long *r) { return __builtin_mul_overflow(a, b, r); }
static int add_ul(unsigned long a, unsigned long b, unsigned long *r) {
    return __builtin_add_overflow(a, b, r);
}
static int sub_ul(unsigned long a, unsigned long b, unsigned long *r) {
    return __builtin_sub_overflow(a, b, r);
}
static int mul_ul(unsigned long a, unsigned long b, unsigned long *r) {
    return __builtin_mul_overflow(a, b, r);
}
static int add_ll(long long a, long long b, long long *r) {
    return __builtin_add_overflow(a, b, r);
}
static int sub_ll(long long a, long long b, long long *r) {
    return __builtin_sub_overflow(a, b, r);
}
static int mul_ll(long long a, long long b, long long *r) {
    return __builtin_mul_overflow(a, b, r);
}

/* Exact reference for 32-bit operands: compute in long long, then compare. */
static void check_s32(int a, int b) {
    long long s = (long long)a + b, d = (long long)a - b, p = (long long)a * b;
    int r, ov;
    ov = add_s(a, b, &r);
    ASSERT(s > INT_MAX_ || s < INT_MIN_, ov);
    ASSERT((int)(unsigned)s, r);
    ov = sub_s(a, b, &r);
    ASSERT(d > INT_MAX_ || d < INT_MIN_, ov);
    ASSERT((int)(unsigned)d, r);
    ov = mul_s(a, b, &r);
    ASSERT(p > INT_MAX_ || p < INT_MIN_, ov);
    ASSERT((int)(unsigned)p, r);
}

static void check_u32(unsigned a, unsigned b) {
    unsigned long long s = (unsigned long long)a + b, p = (unsigned long long)a * b;
    unsigned r;
    int ov;
    ov = add_u(a, b, &r);
    ASSERT(s > UINT_MAX_, ov);
    ASSERT((unsigned)s, r);
    ov = sub_u(a, b, &r);
    ASSERT(b > a, ov);
    ASSERT((unsigned)(a - b), r);
    ov = mul_u(a, b, &r);
    ASSERT(p > UINT_MAX_, ov);
    ASSERT((unsigned)p, r);
}

/* 64-bit reference using inequalities that cannot overflow themselves. */
static int ref_add_l(long a, long b) {
    return b > 0 ? a > LONG_MAX_ - b : a < LONG_MIN_ - b;
}
static int ref_sub_l(long a, long b) {
    return b < 0 ? a > LONG_MAX_ + b : a < LONG_MIN_ + b;
}
static int ref_mul_l(long a, long b) {
    unsigned long ua = a < 0 ? 0UL - (unsigned long)a : (unsigned long)a;
    unsigned long ub = b < 0 ? 0UL - (unsigned long)b : (unsigned long)b;
    unsigned long lim = ((a < 0) != (b < 0)) ? (1UL << 63) : (1UL << 63) - 1;
    return ua != 0 && ub > lim / ua;
}

static void check_s64(long a, long b) {
    long r;
    int ov = add_l(a, b, &r);
    ASSERT(ref_add_l(a, b), ov);
    if (!ov) ASSERT(a + b, r);
    ov = sub_l(a, b, &r);
    ASSERT(ref_sub_l(a, b), ov);
    if (!ov) ASSERT(a - b, r);
    ov = mul_l(a, b, &r);
    ASSERT(ref_mul_l(a, b), ov);
    if (!ov) ASSERT(a * b, r);
}

static void check_u64(unsigned long a, unsigned long b) {
    unsigned long r;
    int ov = add_ul(a, b, &r);
    ASSERT(a > ULONG_MAX_ - b, ov);
    ASSERT_U(a + b, r);
    ov = sub_ul(a, b, &r);
    ASSERT(b > a, ov);
    ASSERT_U(a - b, r);
    ov = mul_ul(a, b, &r);
    ASSERT(a != 0 && b > ULONG_MAX_ / a, ov);
    if (!ov) ASSERT_U(a * b, r);
}

static void check_ll(long long a, long long b) {
    long long r;
    int ov = add_ll(a, b, &r);
    ASSERT(b > 0 ? a > LLONG_MAX_ - b : a < LLONG_MIN_ - b, ov);
    if (!ov) ASSERT(a + b, r);
    ov = sub_ll(a, b, &r);
    ASSERT(b < 0 ? a > LLONG_MAX_ + b : a < LLONG_MIN_ + b, ov);
    if (!ov) ASSERT(a - b, r);
    ov = mul_ll(a, b, &r);
    ASSERT(ref_mul_l(a, b), ov);
    if (!ov) ASSERT(a * b, r);
}

static const int s32_vals[] = {0, 1, -1, 2, -2, 46340, 46341, -46341, 65536, -65536,
                               1 << 30, -(1 << 30), INT_MAX_, INT_MIN_, INT_MAX_ - 1,
                               INT_MIN_ + 1};
static const unsigned u32_vals[] = {0, 1, 2, 65536, 65537, 2147483648U, UINT_MAX_,
                                    UINT_MAX_ - 1, 4294967295U / 3, 46341};
static const long s64_vals[] = {0, 1, -1, 2, -2, 3037000499L, 3037000500L, -3037000500L,
                                4294967296L, -4294967296L, LONG_MAX_, LONG_MIN_,
                                LONG_MAX_ - 1, LONG_MIN_ + 1, 1L << 62, -(1L << 62)};
static const unsigned long u64_vals[] = {0, 1, 2, 4294967296UL, 4294967295UL,
                                         1UL << 63, ULONG_MAX_, ULONG_MAX_ - 1,
                                         ULONG_MAX_ / 2, 3037000500UL};

static void t_full_range_s32(void) {
    int n = sizeof s32_vals / sizeof s32_vals[0];
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            check_s32(s32_vals[i], s32_vals[j]);
}

static void t_full_range_u32(void) {
    int n = sizeof u32_vals / sizeof u32_vals[0];
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            check_u32(u32_vals[i], u32_vals[j]);
}

static void t_full_range_64(void) {
    int n = sizeof s64_vals / sizeof s64_vals[0];
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            check_s64(s64_vals[i], s64_vals[j]);
    n = sizeof u64_vals / sizeof u64_vals[0];
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            check_u64(u64_vals[i], u64_vals[j]);
    n = sizeof s64_vals / sizeof s64_vals[0];
    for (int i = 0; i < n; i++)
        check_ll(s64_vals[i], s64_vals[n - 1 - i]);
}

/* Mixed operand widths: each operand is exact in the result type. */
static int mix_uchar_int(unsigned char a, int b, int *r) {
    return __builtin_add_overflow(a, b, r);
}
static int mix_schar_int(signed char a, int b, int *r) {
    return __builtin_mul_overflow(a, b, r);
}
static int mix_bool_int(_Bool a, int b, int *r) {
    return __builtin_sub_overflow(a, b, r);
}
static int mix_ushort_long(unsigned short a, long b, long *r) {
    return __builtin_mul_overflow(a, b, r);
}
static int mix_uint_longlong(unsigned int a, long long b, long long *r) {
    return __builtin_add_overflow(a, b, r);
}
static int mix_int_ulong_result(int a, unsigned long b, unsigned long *r) {
    /* Signed operand with an unsigned result: not exact, old backend. */
    return __builtin_add_overflow(a, b, r);
}
static int mix_short_result(int a, int b, short *r) {
    /* Narrow result type: old backend. */
    return __builtin_add_overflow(a, b, r);
}

static void t_mixed_widths(void) {
    int r;
    long lr;
    long long llr;
    unsigned long ulr;
    short sr;
    ASSERT(0, mix_uchar_int(200, -300, &r));
    ASSERT(-100, r);
    ASSERT(1, mix_uchar_int(255, INT_MAX_, &r));
    ASSERT(INT_MIN_ + 254, r);
    ASSERT(0, mix_schar_int(-128, 16777216, &r));
    ASSERT(-2147483648L, r);
    ASSERT(1, mix_schar_int(-128, 16777217, &r));
    ASSERT(1, mix_bool_int(1, INT_MIN_, &r));
    ASSERT(INT_MIN_ + 1, r);
    ASSERT(0, mix_bool_int(1, 1, &r));
    ASSERT(0, r);
    ASSERT(0, mix_ushort_long(65535, 65537L, &lr));
    ASSERT(65535L * 65537L, lr);
    ASSERT(0, mix_uint_longlong(UINT_MAX_, 1LL, &llr));
    ASSERT(4294967296LL, llr);
    ASSERT(0, mix_uint_longlong(UINT_MAX_, LLONG_MIN_ + 1, &llr));
    ASSERT(1, mix_int_ulong_result(-1, 0UL, &ulr));
    ASSERT(0, mix_int_ulong_result(5, 7UL, &ulr));
    ASSERT(12, ulr);
    ASSERT(1, mix_short_result(30000, 30000, &sr));
    ASSERT(0, mix_short_result(100, 200, &sr));
    ASSERT(300, sr);
}

/* Results used in conditions and in expressions. */
static int cond_uses(int a, int b) {
    int r = 0;
    if (__builtin_add_overflow(a, b, &r))
        return -1;
    while (__builtin_mul_overflow(r, 2, &r))
        return -2;
    return !__builtin_sub_overflow(r, 1, &r) ? r : -3;
}

static void t_conditions(void) {
    int r;
    ASSERT(-1, cond_uses(INT_MAX_, 1));
    ASSERT(-1, cond_uses(1 << 30, 1 << 30));
    ASSERT(-2, cond_uses(1 << 29, 1 << 29));
    ASSERT(7, cond_uses(4, 0));
    ASSERT(1, ckd_add(&r, INT_MAX_, 1) ? 1 : 0);
    ASSERT(0, ckd_add(&r, 1, 2) ? 1 : 0);
    ASSERT(3, r);
    ASSERT(1, ckd_mul(&r, 1L << 40, 1L << 40) ? 1 : 0);
}

static void t_ckd(void) {
    int i;
    unsigned u;
    long l;
    unsigned long ul;
    ASSERT(1, ckd_add(&i, INT_MAX_, 1));
    ASSERT(1, ckd_sub(&i, INT_MIN_, 1));
    ASSERT(0, ckd_sub(&i, INT_MIN_ + 1, 1));
    ASSERT(INT_MIN_, i);
    ASSERT(1, ckd_mul(&i, 65536, 65536));
    ASSERT(0, ckd_mul(&i, -46340, 46340));
    ASSERT(-46340 * 46340, i);
    ASSERT(1, ckd_add(&u, 0u, UINT_MAX_ + 0u) ? 0 : 1);
    ASSERT(1, ckd_sub(&u, 0u, 1u));
    ASSERT(UINT_MAX_, u);
    ASSERT(1, ckd_mul(&ul, ULONG_MAX_, 2UL));
    ASSERT(0, ckd_add(&l, LONG_MIN_, LONG_MAX_));
    ASSERT(-1, l);
    ASSERT(1, ckd_add(&l, LONG_MAX_, LONG_MAX_));
}

static void t_result_is_bool(void) {
    int r;
    /* The value of the builtin is 0 or 1, of type bool. */
    ASSERT(1, __builtin_add_overflow(INT_MAX_, 1, &r) == 1);
    ASSERT(0, __builtin_add_overflow(1, 1, &r) == 1);
    _Bool b = __builtin_sub_overflow(INT_MIN_, 1, &r);
    ASSERT(1, b);
}

/* clrsb: leading redundant sign bits, not counting the sign bit. */
static int clrsb_i(int x) { return __builtin_clrsb(x); }
static int clrsb_l(long x) { return __builtin_clrsbl(x); }
static int clrsb_ll(long long x) { return __builtin_clrsbll(x); }

static void t_clrsb_edges(void) {
    ASSERT(31, clrsb_i(0));
    ASSERT(31, clrsb_i(-1));
    ASSERT(30, clrsb_i(1));
    ASSERT(30, clrsb_i(-2));
    ASSERT(0, clrsb_i(INT_MAX_));
    ASSERT(0, clrsb_i(INT_MIN_));
    ASSERT(0, clrsb_i(1 << 30));
    ASSERT(1, clrsb_i(0x3fffffff));
    ASSERT(1, clrsb_i(-(1 << 30)));
    ASSERT(62, clrsb_l(1L));
    ASSERT(63, clrsb_l(0L));
    ASSERT(63, clrsb_ll(-1LL));
    ASSERT(0, clrsb_ll(LLONG_MIN_));
    ASSERT(0, clrsb_l(LONG_MAX_));
    ASSERT(0, clrsb_ll(LLONG_MAX_));
}

/* __builtin_unreachable after an exhaustive switch. */
enum Color { RED, GREEN, BLUE };

static int color_index(enum Color c) {
    switch (c) {
    case RED: return 1;
    case GREEN: return 2;
    case BLUE: return 3;
    }
    __builtin_unreachable();
}

static int unreachable_guard(int x) {
    if (x == 987654)
        __builtin_unreachable();
    return x * 2;
}

static void t_unreachable(void) {
    ASSERT(1, color_index(RED));
    ASSERT(2, color_index(GREEN));
    ASSERT(3, color_index(BLUE));
    ASSERT(20, unreachable_guard(10));
}

int main(void) {
    t_full_range_s32();
    t_full_range_u32();
    t_full_range_64();
    t_mixed_widths();
    t_conditions();
    t_ckd();
    t_result_is_bool();
    t_clrsb_edges();
    t_unreachable();
    printf("OK\n");
    return 0;
}
