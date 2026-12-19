/* GCC/Clang builtins that can be checked at run time: compile-time helpers,
 * floating classification, library-call builtins, bit operations, overflow
 * checking builtins with mixed operand types, alloca and frame addresses. */
#include "test.h"

struct Inner { int arr[4]; char tag; };
struct Outer { char c; struct Inner in; double d; };

static volatile double vzero = 0.0;
static volatile double vone = 1.0;

static unsigned long os0(char *p) { return (unsigned long)__builtin_object_size(p, 0); }
static unsigned long os1(char *p) { return (unsigned long)__builtin_object_size(p, 1); }
static unsigned long os2(char *p) { return (unsigned long)__builtin_object_size(p, 2); }
static unsigned long os3(char *p) { return (unsigned long)__builtin_object_size(p, 3); }

static int dead_branch(int x) {
    if (x == 12345) __builtin_unreachable();
    if (x == 54321) __builtin_trap();
    return x + 1;
}

static void t_compile_time(void) {
    int v = 3;
    ASSERT(42, __builtin_expect(42, 1));
    ASSERT(7, __builtin_expect(v + 4, 7));
    ASSERT(9, __builtin_expect_with_probability(9, 1, 0.9));
    ASSERT(1, __builtin_constant_p(5));
    ASSERT(1, __builtin_constant_p(2 * 3 + 1));
    ASSERT(0, __builtin_constant_p(v));
    ASSERT(1, __builtin_types_compatible_p(int, const int));
    ASSERT(0, __builtin_types_compatible_p(int, long));
    ASSERT(0, __builtin_types_compatible_p(char, signed char));
    ASSERT(1, __builtin_types_compatible_p(int *, int *));
    ASSERT(0, __builtin_types_compatible_p(int *, void *));
    ASSERT(1, __builtin_types_compatible_p(struct Inner, struct Inner));
    ASSERT(1, __builtin_types_compatible_p(unsigned long, unsigned long));
    ASSERT(0, __builtin_types_compatible_p(long long, long));
    ASSERT(5, __builtin_choose_expr(1, 5, 6));
    ASSERT(6, __builtin_choose_expr(0, 5, 6));
    ASSERT(3, __builtin_choose_expr(__builtin_types_compatible_p(int, int), 3, 'x'));
    ASSERT(1, __builtin_classify_type(1) == 1);
    ASSERT(8, __builtin_classify_type(1.0) == 8 ? 8 : 0);
    ASSERT(5, __builtin_classify_type(&v) == 5 ? 5 : 0);
}

static void t_offsetof(void) {
    ASSERT(4, __builtin_offsetof(struct Outer, in));
    ASSERT(4, __builtin_offsetof(struct Outer, in.arr));
    ASSERT(8, __builtin_offsetof(struct Outer, in.arr[1]));
    ASSERT(12, __builtin_offsetof(struct Outer, in.arr[2]));
    ASSERT(20, __builtin_offsetof(struct Outer, in.tag));
    ASSERT(24, __builtin_offsetof(struct Outer, d));
}

static void t_object_size_unknown(void) {
    char buf[4];
    ASSERT(0, os2(buf));
    ASSERT(0, os3(buf));
    ASSERT(-1, (long)os0(buf));
    ASSERT(-1, (long)os1(buf));
}

static void t_inf_nan(void) {
    double inf = __builtin_huge_val();
    ASSERT(1, inf > 1e308);
    ASSERT(1, __builtin_inf() == inf);
    ASSERT(1, __builtin_inff() > 1e38f);
    ASSERT(1, -__builtin_inf() < -1e308);
    ASSERT(1, __builtin_huge_valf() == __builtin_inff());
    double nan1 = __builtin_nan("");
    float nan2 = __builtin_nanf("");
    ASSERT(1, nan1 != nan1);
    ASSERT(1, nan2 != nan2);
    ASSERT(1, __builtin_isnan(nan1));
    ASSERT(0, __builtin_isnan(1.0));
    ASSERT(1, __builtin_isnan(vzero / vzero));
}

static void t_classification(void) {
    double inf = vone / vzero;
    double nan = vzero / vzero;
    double tiny = 1e-310;
    ASSERT(1, __builtin_isinf(inf) != 0);
    ASSERT(0, __builtin_isinf(1.0));
    ASSERT(1, __builtin_isinf_sign(inf) == 1);
    ASSERT(1, __builtin_isinf_sign(-inf) == -1);
    ASSERT(0, __builtin_isinf_sign(2.0));
    ASSERT(1, __builtin_isfinite(2.0) != 0);
    ASSERT(0, __builtin_isfinite(inf) != 0);
    ASSERT(0, __builtin_isfinite(nan) != 0);
    ASSERT(1, __builtin_isnormal(1.0) != 0);
    ASSERT(0, __builtin_isnormal(0.0) != 0);
    ASSERT(0, __builtin_isnormal(tiny) != 0);
    ASSERT(10, __builtin_fpclassify(10, 20, 30, 40, 50, nan));
    ASSERT(20, __builtin_fpclassify(10, 20, 30, 40, 50, inf));
    ASSERT(30, __builtin_fpclassify(10, 20, 30, 40, 50, 1.0));
    ASSERT(40, __builtin_fpclassify(10, 20, 30, 40, 50, tiny));
    ASSERT(50, __builtin_fpclassify(10, 20, 30, 40, 50, -vzero));
    ASSERT(1, __builtin_signbit(-1.0) != 0);
    ASSERT(0, __builtin_signbit(1.0) != 0);
    ASSERT(1, __builtin_signbit(-vzero) != 0);
    ASSERT(0, __builtin_signbit(vzero) != 0);
    ASSERT(1, __builtin_signbit(-2.5f) != 0);
    ASSERT(0, __builtin_signbit(0.5f) != 0);
}

static void t_comparison_builtins(void) {
    double a = 1.0, b = 2.0, n = vzero / vzero;
    ASSERT(1, __builtin_isgreater(b, a) != 0);
    ASSERT(0, __builtin_isgreater(a, b) != 0);
    ASSERT(1, __builtin_isgreaterequal(a, a) != 0);
    ASSERT(1, __builtin_isless(a, b) != 0);
    ASSERT(1, __builtin_islessequal(b, b) != 0);
    ASSERT(1, __builtin_islessgreater(a, b) != 0);
    ASSERT(0, __builtin_islessgreater(a, a) != 0);
    ASSERT(1, __builtin_isunordered(n, a) != 0);
    ASSERT(0, __builtin_isunordered(a, b) != 0);
    ASSERT(0, __builtin_isgreater(n, a) != 0);
    ASSERT(0, __builtin_isless(n, a) != 0);
}

static void t_math_builtins(void) {
    ASSERT_DBL(2.5, __builtin_fabs(-2.5));
    ASSERT_DBL(1.5, __builtin_fabsf(-1.5f));
    ASSERT_DBL(-3.0, __builtin_copysign(3.0, -1.0));
    ASSERT_DBL(3.0, __builtin_copysign(-3.0, 1.0));
    ASSERT_DBL(4.0, __builtin_sqrt(16.0));
    ASSERT_DBL(4.0, __builtin_sqrtf(16.0f));
    ASSERT_DBL(-0.0, __builtin_copysignf(0.0f, -1.0f));
}

static void t_library_builtins(void) {
    char a[8];
    char b[8];
    char *p;
    __builtin_memset(a, 'x', sizeof a);
    ASSERT('x', a[7]);
    __builtin_memcpy(b, "abcdefg", 8);
    ASSERT(0, __builtin_memcmp(b, "abcdefg", 8));
    __builtin_memmove(a + 1, a, 3);
    ASSERT('x', a[3]);
    ASSERT(7, __builtin_strlen("1234567"));
    ASSERT(0, __builtin_strcmp("same", "same"));
    ASSERT(1, __builtin_strcmp("b", "a") > 0);
    ASSERT(0, __builtin_strncmp("abcX", "abcY", 3));
    __builtin_strcpy(a, "copy");
    ASSERT(0, __builtin_strcmp(a, "copy"));
    char nd[] = "needle";
    p = __builtin_strchr(nd, 'd');
    ASSERT('d', *p);
    ASSERT(3, p - nd);
    ASSERT(5, __builtin_abs(-5));
    ASSERT(7, __builtin_labs(-7L));
    ASSERT(9, __builtin_llabs(-9LL));
    void *m = __builtin_malloc(16);
    ASSERT(1, m != 0);
    __builtin_free(m);
}

static void t_bit_builtins(void) {
    ASSERT(31, __builtin_clz(1));
    ASSERT(0, __builtin_clz(0x80000000u));
    ASSERT(63, __builtin_clzl(1UL));
    ASSERT(23, __builtin_clzll(1ULL << 40));
    ASSERT(3, __builtin_ctz(8));
    ASSERT(50, __builtin_ctzl(1UL << 50));
    ASSERT(0, __builtin_ctzll(1ULL));
    ASSERT(8, __builtin_popcount(0xFF));
    ASSERT(64, __builtin_popcountl(~0UL));
    ASSERT(8, __builtin_popcountll(0xF0F0ULL));
    ASSERT(0, __builtin_ffs(0));
    ASSERT(4, __builtin_ffs(8));
    ASSERT(41, __builtin_ffsl(1L << 40));
    ASSERT(64, __builtin_ffsll(1LL << 63));
    ASSERT(1, __builtin_parity(7));
    ASSERT(0, __builtin_parity(3));
    ASSERT(1, __builtin_parityl(7UL));
    ASSERT(0, __builtin_parityll(3ULL));
    ASSERT(30, __builtin_clrsb(1));
    ASSERT(31, __builtin_clrsb(-1));
    ASSERT(62, __builtin_clrsbl(1L));
    ASSERT(63, __builtin_clrsbll(-1LL));
    ASSERT(0x3412, __builtin_bswap16(0x1234));
    ASSERT_U(0x78563412u, __builtin_bswap32(0x12345678u));
    ASSERT_U(0x0807060504030201ull, __builtin_bswap64(0x0102030405060708ull));
    ASSERT(31, __builtin_clz(1u));
}

static void t_overflow_builtins(void) {
    int r;
    unsigned int ur;
    long long lr;
    unsigned long long ulr;
    ASSERT(1, __builtin_add_overflow(2147483647, 1, &r));
    ASSERT(-2147483647 - 1, r);
    ASSERT(0, __builtin_add_overflow(2, 3, &r));
    ASSERT(5, r);
    ASSERT(0, __builtin_add_overflow(-1, 2u, &ur));
    ASSERT_U(1, ur);
    ASSERT(1, __builtin_sub_overflow(0u, 1, &ur));
    ASSERT_U(0xFFFFFFFFu, ur);
    ASSERT(1, __builtin_mul_overflow(65536, 65536, &r));
    ASSERT(0, __builtin_mul_overflow(65536, 65536, &lr));
    ASSERT(4294967296LL, lr);
    ASSERT(1, __builtin_mul_overflow(-2147483647, 2, &r));
    ASSERT(1, __builtin_sub_overflow(-2147483647 - 1, 1, &r));
    ASSERT(1, __builtin_add_overflow(0xFFFFFFFFFFFFFFFFull, 1ull, &ulr));
    ASSERT_U(0, ulr);
    ASSERT(1, __builtin_sadd_overflow(2147483647, 1, &r));
    ASSERT(0, __builtin_uadd_overflow(4000000000u, 294967295u, &ur));
    ASSERT_U(4294967295u, ur);
    ASSERT(1, __builtin_uaddl_overflow(0xFFFFFFFFFFFFFFFFul, 1ul, &ulr));
    ASSERT(1, __builtin_saddll_overflow(0x7FFFFFFFFFFFFFFFLL, 1LL, &lr));
    ASSERT(0, __builtin_ssubl_overflow(10L, 3L, &lr));
    ASSERT(7, lr);
    ASSERT(1, __builtin_usubll_overflow(1ULL, 2ULL, &ulr));
    ASSERT(1, __builtin_smull_overflow(1L << 62, 4L, &lr));
    ASSERT(0, __builtin_umulll_overflow(3ULL, 5ULL, &ulr));
    ASSERT_U(15, ulr);
    short s;
    ASSERT(0, __builtin_add_overflow((short)1, (short)2, &s));
    ASSERT(3, s);
    ASSERT(0, __builtin_mul_overflow((unsigned char)200, (unsigned char)2, &r));
    ASSERT(400, r);
}

static void t_dead_code_and_alloca(void) {
    ASSERT(2, dead_branch(1));
    int n = 40;
    char *p = (char *)__builtin_alloca(n);
    int i;
    for (i = 0; i < n; i++) p[i] = (char)i;
    ASSERT(39, p[39]);
    ASSERT(0, p[0]);
    char *q = (char *)__builtin_alloca(16);
    ASSERT(1, q != 0);
}

static void t_frames_and_prefetch(void) {
    void *fa = __builtin_frame_address(0);
    void *ra = __builtin_return_address(0);
    ASSERT(1, fa != 0);
    ASSERT(1, ra != 0);
    int x = 5;
    __builtin_prefetch(&x);
    __builtin_prefetch(&x, 1, 3);
    ASSERT(5, x);
    void *al = __builtin_assume_aligned(&x, 4);
    ASSERT(1, al == (void *)&x);
}

int main(void) {
    t_compile_time();
    t_offsetof();
    t_object_size_unknown();
    t_inf_nan();
    t_classification();
    t_comparison_builtins();
    t_math_builtins();
    t_library_builtins();
    t_bit_builtins();
    t_overflow_builtins();
    t_dead_code_and_alloca();
    t_frames_and_prefetch();
    printf("OK\n");
    return 0;
}
