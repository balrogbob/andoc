/* float and double: arithmetic, mixed-type operations, conversions to and
 * from every integer type (including large unsigned 64-bit values), NaN and
 * infinity comparisons, -0.0, rounding of casts. long double is in
 * longdouble.c. */
#include "test.h"

static volatile double vzero = 0.0;
static volatile double vone = 1.0;
static volatile float fzero = 0.0f;

static double nan_value(void) { return vzero / vzero; }
static double inf_value(void) { return vone / vzero; }

static void t_double_arith(void) {
    double a = 1.5, b = 0.25;
    ASSERT_DBL(1.75, a + b);
    ASSERT_DBL(1.25, a - b);
    ASSERT_DBL(0.375, a * b);
    ASSERT_DBL(6, a / b);
    ASSERT_DBL(-1.5, -a);
    ASSERT_DBL(1.5, +a);
    ASSERT_DBL(3, a + a);
    ASSERT_DBL(0.25, b * 1.0);
    ASSERT_DBL(-2.5, 2.5 * -1.0);
    ASSERT_TRUE(1.0 / 3.0 == 0.3333333333333333);
    ASSERT_DBL(1e10, 1e5 * 1e5);
    ASSERT_DBL(0.5, 2 / 4.0);
    ASSERT_DBL(2.0, 5 / 2.0 - 0.5);
}

static void t_float_arith(void) {
    float a = 1.5f, b = 0.25f;
    ASSERT_DBL(1.75, a + b);
    ASSERT_DBL(0.375, a * b);
    ASSERT_DBL(6, a / b);
    ASSERT_DBL(-1.5, -a);
    ASSERT_TRUE(sizeof(a * b) == 4);
    ASSERT_TRUE(sizeof(a + 1.0) == 8);
    float third = 1.0f / 3.0f;
    ASSERT_TRUE(third == 0.33333334f);
    ASSERT_DBL(4194304.0, 4194303.0f + 1.0f);
    ASSERT_DBL(16777216.0, 16777216.0f + 1.0f);
}

static void t_mixed_arith(void) {
    int i = 3;
    float f = 0.5f;
    double d = 0.125;
    ASSERT_DBL(3.5, i + f);
    ASSERT_DBL(3.125, i + d);
    ASSERT_DBL(1.5, f * i);
    ASSERT_DBL(0.625, f + d);
    ASSERT_DBL(1.0, i / 3 * 3.0 / 3.0 * 1.0);
    ASSERT_DBL(1.0, 3 / 2.0 * 2 / 3);
    ASSERT_DBL(3.0, (double)i);
    ASSERT_DBL(1.0, (double)(i / 2) + 0.0 * 0);
}

static void t_compound_float(void) {
    double d = 10;
    d += 2.5;
    ASSERT_DBL(12.5, d);
    d /= 5;
    ASSERT_DBL(2.5, d);
    d *= 4;
    ASSERT_DBL(10, d);
    d -= 0.5;
    ASSERT_DBL(9.5, d);
    int i = 7;
    i /= 2.0;
    ASSERT(3, i);
    i += 1.9;
    ASSERT(4, i);
    float f = 3;
    f *= 0.5f;
    ASSERT_DBL(1.5, f);
    d++;
    ASSERT_DBL(10.5, d);
    --d;
    ASSERT_DBL(9.5, d);
}

static void t_int_to_float(void) {
    ASSERT_DBL(-7, (double)-7);
    ASSERT_DBL(255, (double)(unsigned char)255);
    ASSERT_DBL(-128, (double)(signed char)-128);
    ASSERT_DBL(65535, (float)(unsigned short)65535);
    ASSERT_DBL(16777216, (float)16777217);
    ASSERT_DBL(4294967295.0, (double)4294967295u);
    ASSERT_DBL(2147483647.0, (double)2147483647);
    ASSERT_DBL(9007199254740992.0, (double)9007199254740992LL);
    ASSERT_DBL(18446744073709551616.0, (double)0xFFFFFFFFFFFFFFFFull);
    ASSERT_DBL(9223372036854775808.0, (double)0x8000000000000001ull);
    ASSERT_DBL(-9223372036854775808.0, (double)(-9223372036854775807LL - 1));
    ASSERT_DBL(1099511627776.0, (double)(1LL << 40));
}

static void t_float_to_int(void) {
    ASSERT(3, (int)3.9);
    ASSERT(-3, (int)-3.9);
    ASSERT(0, (int)0.999);
    ASSERT(-1, (int)-1.0);
    ASSERT(3, (unsigned)3.9);
    ASSERT(200, (unsigned char)200.7);
    ASSERT(-128, (signed char)-128.9);
    ASSERT(65535, (unsigned short)65535.5f);
    ASSERT(2147483647, (int)2147483647.0);
    ASSERT(-2147483648L, (long)-2147483648.0);
    ASSERT(4294967295L, (unsigned int)4294967295.0);
    ASSERT_U(10000000000000000000ull, (unsigned long long)1e19);
    ASSERT_U(9223372036854777856ull, (unsigned long long)9223372036854777856.0);
    ASSERT_U(9223372036854775808ull, (unsigned long)9223372036854775808.0);
    ASSERT(1, (long long)1.99 == 1);
    ASSERT(1, (_Bool)0.5);
    ASSERT(0, (_Bool)0.0);
    ASSERT(-1, (long long)-1.0e0);
}

static void t_large_unsigned_roundtrip(void) {
    unsigned long long big = 0xFFFFFFFFFFFFF800ull;
    double d = (double)big;
    ASSERT_DBL(18446744073709549568.0, d);
    ASSERT_U(big, (unsigned long long)d);
    unsigned long long two63 = 0x8000000000000000ull;
    ASSERT_DBL(9223372036854775808.0, (double)two63);
    ASSERT_U(two63, (unsigned long long)(double)two63);
    ASSERT_U(3000000000ull, (unsigned long long)(double)3000000000u);
    ASSERT_U(1, (unsigned long long)1.5);
}

static void t_nan(void) {
    double n = nan_value();
    ASSERT(0, n == n);
    ASSERT(1, n != n);
    ASSERT(0, n < 1);
    ASSERT(0, n > 1);
    ASSERT(0, n <= 1);
    ASSERT(0, n >= 1);
    ASSERT(0, n == 0);
    ASSERT(1, n != 0);
    ASSERT(1, !(n < 1) && !(n >= 1));
    float f = (float)n;
    ASSERT(0, f == f);
    ASSERT(1, f != f);
    ASSERT(1, n == n ? 0 : 1);
}

static void t_inf(void) {
    double inf = inf_value();
    ASSERT(1, inf > 1e308);
    ASSERT(1, -inf < -1e308);
    ASSERT(1, inf == inf);
    ASSERT(0, inf - inf == 0);
    ASSERT(1, inf - inf != inf - inf);
    ASSERT(1, 1.0 / inf == 0.0);
    ASSERT(1, inf * 0 != inf * 0);
    ASSERT_DBL(-1.0 / vzero, -inf_value());
}

static void t_negative_zero(void) {
    double nz = -vzero;
    ASSERT_DBL(-0.0, nz);
    ASSERT_DBL(0.0, vzero);
    ASSERT(1, nz == vzero);
    ASSERT_DBL(-0.0, 0.0 * -1.0);
    ASSERT_DBL(-0.0, -0.0);
    ASSERT_DBL(0.0, -0.0 + 0.0);
    ASSERT_DBL(-inf_value(), 1.0 / nz);
    ASSERT_DBL(inf_value(), 1.0 / vzero);
    float fnz = -fzero;
    ASSERT_DBL(-0.0, fnz);
}

static void t_rounding_casts(void) {
    ASSERT_DBL(0.100000001490116119384765625, (double)0.1f);
    ASSERT_TRUE((double)0.1f == 0.100000001490116119384765625);
    ASSERT_TRUE((float)0.1 == 0.1f);
    ASSERT_TRUE((float)1e-45 > 0.0f);
    ASSERT_DBL(2.0, (double)(float)2.0000001);
    ASSERT_DBL(0.0, (double)(float)1e-50);
    ASSERT_DBL(2.5, (float)2.5);
    ASSERT_TRUE(0.5 + 0.25 == 0.75);
    ASSERT_DBL(3.0, (double)(int)3.99999);
}

static void t_comparisons(void) {
    double a = 1.0, b = 2.0;
    ASSERT(1, a < b);
    ASSERT(0, a > b);
    ASSERT(1, a <= 1.0);
    ASSERT(1, b >= 2.0f);
    ASSERT(1, 0.1 + 0.2 != 0.3);
    ASSERT(1, 0.5 == 0.5f);
    ASSERT(0, 0.1 == 0.1f);
    ASSERT(1, 1e-300 > 0);
    ASSERT(1, 1.0 && 0.0 == 0);
    ASSERT(0, !1.5);
    ASSERT(1, !0.0);
}

static void t_float_precision(void) {
    double big = 1e300;
    ASSERT_TRUE(4.9e-324 > 0);
    ASSERT_TRUE(4.9e-324 / 2 == 0);
    ASSERT_DBL(1.7976931348623157e308, 1.7976931348623157e308);
    ASSERT_DBL(123456792.0, 123456789.0f);
    ASSERT_DBL(0.0, 1.0 - 1.0);
    ASSERT_DBL(1.0, 3.0 * (1.0 / 3.0));
}

static void t_float_members(void) {
    struct { float f; double d; } s;
    s.f = 1.25f;
    s.d = s.f * 4;
    ASSERT_DBL(5.0, s.d);
    float arr[3] = { 0.5f, 1.5f, 2.5f };
    double sum = 0;
    int i;
    for (i = 0; i < 3; i++) sum += arr[i];
    ASSERT_DBL(4.5, sum);
    double darr[2] = { -1, 0.5 };
    ASSERT_DBL(-0.5, darr[0] + darr[1]);
}

int main(void) {
    t_double_arith();
    t_float_arith();
    t_mixed_arith();
    t_compound_float();
    t_int_to_float();
    t_float_to_int();
    t_large_unsigned_roundtrip();
    t_nan();
    t_inf();
    t_negative_zero();
    t_rounding_casts();
    t_comparisons();
    t_float_precision();
    t_float_members();
    printf("OK\n");
    return 0;
}
