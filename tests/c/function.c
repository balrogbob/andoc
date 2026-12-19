/* Functions: recursion, many integer and floating arguments (in and beyond
 * registers), function pointers, K&R definitions, implicit-int promotion of
 * narrow return types, static functions, mixed argument classes. */
#include "test.h"

static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static long fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }
static int is_even(int n);
static int is_odd(int n) { return n == 0 ? 0 : is_even(n - 1); }
static int is_even(int n) { return n == 0 ? 1 : is_odd(n - 1); }

static long sum12(int a, int b, int c, int d, int e, int f, int g, int h,
                  int i, int j, int k, int l) {
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h + 9 * i
         + 10 * j + 11 * k + 12 * l;
}

static long mixed_long12(long a, int b, long c, int d, long e, int f, long g, int h,
                         long i, int j, long k, int l) {
    return a - b + c - d + e - f + g - h + i - j + k - l;
}

static double dsum10(double a, double b, double c, double d, double e,
                     double f, double g, double h, double i, double j) {
    return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8 + i * 9 + j * 10;
}

static double mixed_dbl(int a, double b, int c, double d, long e, double f,
                        char g, double h, short i, double j, unsigned k, double l,
                        int m, double n) {
    return a + b + c * 10 + d * 100 + e * 1000 + f * 10000 + g + h * 2 + i + j * 3
         + k + l * 4 + m + n * 5;
}

static float fsum(float a, float b, float c, float d, float e, float f, float g,
                  float h, float i, float j, float k) {
    return a + b + c + d + e + f + g + h + i + j + k;
}

static double many_regs(int a1, int a2, int a3, int a4, int a5, int a6, int a7,
                        int a8, double d1, double d2, double d3, double d4,
                        double d5, double d6, double d7, double d8, double d9) {
    return (a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8) + d1 + d2 + d3 + d4 + d5 + d6 + d7 + d8 + d9 * 2;
}

static int add(int a, int b) { return a + b; }
static int mul(int a, int b) { return a * b; }
static int sub(int a, int b) { return a - b; }

static int apply(int (*op)(int, int), int x, int y) { return op(x, y); }

static char ret_char(int x) { return (char)x; }
static signed char ret_schar(int x) { return (signed char)x; }
static short ret_short(int x) { return (short)x; }
static unsigned char ret_uchar(int x) { return (unsigned char)x; }
static _Bool ret_bool(int x) { return x; }
static unsigned short ret_ushort(int x) { return (unsigned short)x; }
static float ret_float(float x) { return x * 2; }
static double ret_double(double x) { return x / 4; }
static long long ret_ll(long long x) { return x << 3; }

static int kr_def(a, b, c)
    int a;
    char b;
    short c;
{
    return a * 100 + b * 10 + c;
}

static double kr_float(x, y)
    float x;
    double y;
{
    return x + y;
}

static unsigned char kr_uchar(v)
    unsigned char v;
{
    return v + 1;
}

static int unknown_params();
static int unknown_params(a, b)
    int a, b;
{
    return a - b;
}

static int counter(void) {
    static int n = 0;
    return ++n;
}

static int call_counter(int times) {
    int i, last = 0;
    for (i = 0; i < times; i++) last = counter();
    return last;
}

static int (*table[4])(int, int) = { add, mul, sub, 0 };

static int compose(int x) {
    return apply(add, apply(mul, x, 2), 1);
}

static int twice(int (*f)(int), int x) { return f(f(x)); }
static int inc(int x) { return x + 1; }
static int sq(int x) { return x * x; }

static void t_recursion(void) {
    ASSERT(0, fib(0));
    ASSERT(1, fib(1));
    ASSERT(55, fib(10));
    ASSERT(6765, fib(20));
    ASSERT(1, fact(0));
    ASSERT(3628800, fact(10));
    ASSERT(2432902008176640000L, fact(20));
    ASSERT(1, is_even(10));
    ASSERT(0, is_even(7));
    ASSERT(1, is_odd(7));
}

static void t_many_int_args(void) {
    ASSERT(78, sum12(1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1));
    ASSERT(780, sum12(10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10));
    ASSERT(-1, sum12(-1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0));
    ASSERT(144, sum12(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12));
    ASSERT(189, mixed_long12(10, 1, 20, 2, 30, 3, 40, 4, 50, 5, 60, 6));
    ASSERT(0, mixed_long12(1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1));
}

static void t_many_double_args(void) {
    ASSERT_DBL(55, dsum10(1, 1, 1, 1, 1, 1, 1, 1, 1, 1));
    ASSERT_DBL(0.5, dsum10(0.5, 0, 0, 0, 0, 0, 0, 0, 0, 0));
    ASSERT_DBL(10, dsum10(0, 0, 0, 0, 0, 0, 0, 0, 0, 1));
    ASSERT_DBL(65452, mixed_dbl(1, 2.0, 3, 4.0, 5, 6.0, 2, 1.0, 1, 1.0, 1u, 1.0, 1, 1.0));
    ASSERT_DBL(66, fsum(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11));
    ASSERT_DBL(90, many_regs(1, 2, 3, 4, 5, 6, 7, 8, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0));
}

static void t_function_pointers(void) {
    ASSERT(5, apply(add, 2, 3));
    ASSERT(20, apply(mul, 4, 5));
    ASSERT(6, apply(sub, 10, 4));
    ASSERT(13, table[0](6, 7));
    ASSERT(42, (*table[1])(6, 7));
    ASSERT(-1, table[2](6, 7));
    ASSERT(1, table[3] == 0);
    ASSERT(11, compose(5));
    ASSERT(81, twice(sq, 3));
    ASSERT(5, twice(inc, 3));
    ASSERT(3, (&add)(1, 2));
    int (*fp)(int, int) = mul;
    ASSERT(12, fp(3, 4));
    ASSERT(1, fp == mul);
}

static void t_return_types(void) {
    ASSERT(100, ret_char(100));
    ASSERT(-56, ret_schar(200));
    ASSERT(-1, ret_schar(-1));
    ASSERT(127, ret_schar(127));
    ASSERT(4464, ret_short(70000));
    ASSERT(-2, ret_short(-2));
    ASSERT(44, ret_uchar(300));
    ASSERT(1, ret_bool(5));
    ASSERT(0, ret_bool(0));
    ASSERT(1, ret_bool(-3));
    ASSERT(65535, ret_ushort(-1));
    ASSERT_DBL(2.5, ret_float(1.25f));
    ASSERT_DBL(2.5, ret_double(10.0));
    ASSERT(24, ret_ll(3));
    ASSERT(-8, ret_ll(-1));
}

static void t_kr_definitions(void) {
    ASSERT(123, kr_def(1, 2, 3));
    ASSERT_DBL(3.75, kr_float(1.5f, 2.25));
    ASSERT(0, kr_uchar(255));
    ASSERT(43, kr_uchar(42));
    ASSERT(6, unknown_params(10, 4));
}

static void t_static_state(void) {
    ASSERT(3, call_counter(3));
    ASSERT(5, call_counter(2));
    ASSERT(6, counter() + 0);
}

int main(void) {
    t_recursion();
    t_many_int_args();
    t_many_double_args();
    t_function_pointers();
    t_return_types();
    t_kr_definitions();
    t_static_state();
    printf("OK\n");
    return 0;
}
