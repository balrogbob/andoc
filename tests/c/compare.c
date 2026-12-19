/* Relational, equality and logical operators; short-circuit evaluation;
 * comparisons across signedness and widths; the ?: operator. */
#include "test.h"

static int calls;
static int tick(int v) { calls++; return v; }

static volatile int vneg = -1;
static volatile unsigned vmax = 0xFFFFFFFFu;

static void t_relational(void) {
    ASSERT(1, 1 < 2);
    ASSERT(0, 2 < 2);
    ASSERT(1, 2 <= 2);
    ASSERT(0, 3 <= 2);
    ASSERT(1, 3 > 2);
    ASSERT(0, 2 > 2);
    ASSERT(1, 2 >= 2);
    ASSERT(0, 1 >= 2);
    ASSERT(1, -5 < -4);
    ASSERT(0, -4 < -5);
    ASSERT(1, -1 < 0);
    ASSERT(1, 0 >= -1);
}

static void t_unsigned_compare(void) {
    /* -1 becomes UINT_MAX when compared with unsigned */
    ASSERT(0, -1 < 0u);
    ASSERT(1, -1 > 0u);
    ASSERT(1, vneg > 0u);
    ASSERT(0, vmax < 1u);
    ASSERT(1, vmax >= 0xFFFFFFFFu);
    ASSERT(0, 1u > -2);
    /* unsigned long vs signed int */
    unsigned long ul = 5;
    ASSERT(1, ul < -1);
    /* signed char vs unsigned char promote to int */
    signed char sc = -1;
    unsigned char uc = 1;
    ASSERT(1, sc < uc);
    /* long long vs unsigned int: long long can hold all unsigned int */
    long long ll = -1;
    unsigned int ui = 1;
    ASSERT(1, ll < ui);
    unsigned long long ull = 0xFFFFFFFFFFFFFFFFull;
    ASSERT(1, ull > 0);
    ASSERT(0, ull < ull);
    ASSERT(1, ull >= ull);
    ASSERT(1, 0x8000000000000000ull > 0x7FFFFFFFFFFFFFFFull);
}

static void t_equality(void) {
    ASSERT(1, 3 == 3);
    ASSERT(0, 3 == 4);
    ASSERT(1, 3 != 4);
    ASSERT(0, 3 != 3);
    ASSERT(1, 'A' == 65);
    ASSERT(1, (char)0x141 == 'A');
    ASSERT(1, (unsigned char)-1 == 255);
    ASSERT(1, (short)65536 == 0);
    ASSERT(1, 0x100000000LL == (long long)1 << 32);
    ASSERT(0, 0x100000000LL == 0);
    ASSERT(1, -1 == 0xFFFFFFFF);
    ASSERT(1, (unsigned)-1 == 0xFFFFFFFFu);
    ASSERT(1, 1.0 == 1);
    ASSERT(0, 0.5 == 1);
    ASSERT(1, 1.5f != 1.25f);
}

static void t_logical(void) {
    ASSERT(1, 1 && 1);
    ASSERT(0, 1 && 0);
    ASSERT(0, 0 && 1);
    ASSERT(0, 0 || 0);
    ASSERT(1, 0 || 1);
    ASSERT(1, 1 || 0);
    ASSERT(1, 2 && 3);
    ASSERT(1, 0.5 || 0);
    ASSERT(0, 0.0 && 1);
    ASSERT(1, !0 && !!7);
    int *p = 0;
    ASSERT(0, p && *p);
    ASSERT(1, !p || *p);
    ASSERT(1, (1 && 0) == 0);
    ASSERT(1, (0 || 0) == 0);
    ASSERT(1, (0 || 5) * 5 / 5);
}

static void t_short_circuit(void) {
    int r;
    calls = 0;
    r = tick(0) && tick(1);
    ASSERT(0, r);
    ASSERT(1, calls);
    calls = 0;
    r = tick(1) || tick(1);
    ASSERT(1, r);
    ASSERT(1, calls);
    calls = 0;
    r = tick(1) && tick(2) && tick(0) && tick(3);
    ASSERT(0, r);
    ASSERT(3, calls);
    calls = 0;
    r = tick(0) || tick(0) || tick(7) || tick(0);
    ASSERT(1, r);
    ASSERT(3, calls);
    calls = 0;
    r = tick(0) & tick(1);
    ASSERT(0, r);
    ASSERT(2, calls);
    calls = 0;
    r = tick(1) | tick(0);
    ASSERT(1, r);
    ASSERT(2, calls);
}

static void t_ternary(void) {
    ASSERT(1, 1 ? 1 : 2);
    ASSERT(2, 0 ? 1 : 2);
    ASSERT(-5, vneg < 0 ? -5 : 5);
    int a = 4, b = 9;
    ASSERT(9, a > b ? a : b);
    ASSERT(4, a < b ? a : b);
    calls = 0;
    int r = 1 ? tick(10) : tick(20);
    ASSERT(10, r);
    ASSERT(1, calls);
    calls = 0;
    r = 0 ? tick(10) : tick(20);
    ASSERT(20, r);
    ASSERT(1, calls);
    /* mixed arithmetic types: result is the usual arithmetic conversion */
    ASSERT_U(0xFFFFFFFFu, 1 ? vmax : 0);
    ASSERT(-1, 1 ? -1 : 0u ? 0 : 0);
    ASSERT(1, (0 ? -1 : 0u) == 0);
    ASSERT(1, (1 ? 'a' : 0) == 97);
    /* nested */
    ASSERT(3, 1 ? 0 ? 2 : 3 : 4);
    ASSERT(4, 0 ? 2 : 0 ? 3 : 4);
    /* the chosen operand's value, not converted to the other type */
    ASSERT(300, 1 ? (unsigned char)300 + 256 : 0);
}

static void t_chain(void) {
    int x = 5;
    ASSERT(1, 1 < 2 == 1);
    ASSERT(0, (1 < 2) > 1);
    ASSERT(1, 1 == (x > 4));
    ASSERT(1, (x & 1) == 1);
    ASSERT(1, x != 0 && x < 10 && x > 0);
    ASSERT(0, x > 10 || x < 0);
}

static void t_pointers_compare(void) {
    int arr[4] = {1, 2, 3, 4};
    int *p = &arr[0];
    int *q = &arr[3];
    ASSERT(1, p < q);
    ASSERT(0, p > q);
    ASSERT(1, p <= p);
    ASSERT(1, q != p);
    ASSERT(1, p == arr);
    ASSERT(1, q - p == 3);
    ASSERT(0, p == 0);
    ASSERT(1, (void *)0 == 0);
    char buf[2];
    ASSERT(1, buf + 1 > buf);
    ASSERT(1, (char *)arr < (char *)(arr + 1) + 4);
}

static void t_float_compare(void) {
    double a = 1.5, b = 2.5;
    ASSERT(1, a < b);
    ASSERT(0, a >= b);
    ASSERT(1, -0.0 == 0.0);
    ASSERT(1, a * 2 == b + 0.5);
    float f = 0.1f;
    ASSERT(1, f == 0.1f);
    ASSERT(0, f == 0.1);
    ASSERT(1, (double)f > 0.1 - 0.00000001 && (double)f < 0.1 + 0.00000001);
    ASSERT(1, 3 > 2.9999999);
    ASSERT(1, 2 == 2.0f);
}

static void t_bool_values(void) {
    _Bool b = 2;
    ASSERT(1, b);
    b = 0;
    ASSERT(0, b);
    b = 0.5;
    ASSERT(1, b);
    ASSERT(1, (_Bool)1 == (_Bool)42);
    ASSERT(1, ((_Bool)0 == 0));
    ASSERT(1, sizeof(_Bool) == 1);
    ASSERT(1, 1 == !!3);
    ASSERT(0, (_Bool)1 + (_Bool)1 - 2);
}

static void t_comparison_result_type(void) {
    ASSERT(4, sizeof(1 < 2));
    ASSERT(4, sizeof(1.0 == 2.0));
    ASSERT(4, sizeof(!0));
    ASSERT(4, sizeof(1 && 0));
}

int main(void) {
    t_relational();
    t_unsigned_compare();
    t_equality();
    t_logical();
    t_short_circuit();
    t_ternary();
    t_chain();
    t_pointers_compare();
    t_float_compare();
    t_bool_values();
    t_comparison_result_type();
    printf("OK\n");
    return 0;
}
