/* Integer arithmetic: every operator, every width and signedness,
 * promotions, wrap-around of unsigned types, division and shifts. */
#include "test.h"

static int neg(int x) { return -x; }
static volatile int vone = 1;
static volatile long vlong_big = 0x123456789LL;

static void t_add_sub(void) {
    int a = 7, b = -3;
    ASSERT(4, a + b);
    ASSERT(10, a - b);
    ASSERT(-10, b - a);
    ASSERT(0, a - a);
    unsigned int ua = 5, ub = 9;
    ASSERT_U(4294967292u, ua - ub);
    unsigned char uc = 250;
    ASSERT(4, (unsigned char)(uc + 10));
    signed char sc = 127;
    ASSERT(-128, (signed char)(sc + 1));
    unsigned short us = 65535;
    ASSERT(0, (unsigned short)(us + 1));
    unsigned long long ull = 0xFFFFFFFFFFFFFFFFull;
    ASSERT_U(0, ull + 1);
    ASSERT_U(0xFFFFFFFFFFFFFFFFull, 0ull - 1ull);
    ASSERT_U(0x8000000000000000ull, 0x4000000000000000ull * 2ull);
}

static void t_mul(void) {
    ASSERT(42, 6 * 7);
    ASSERT(-42, 6 * -7);
    ASSERT(42, -6 * -7);
    ASSERT_U(0xFFFFFFFEu, 0x7FFFFFFFu * 2u);
    ASSERT(0x10000000, 0x2000 * 0x8000);
    ASSERT_U(1ull << 63, (1ull << 62) * 2ull);
    unsigned int m = 0x10000u;
    ASSERT_U(0, m * m);
    ASSERT(-2, (short)(-1) * 2);
    ASSERT(255 * 255, (unsigned char)255 * (unsigned char)255);
}

static void t_div_mod(void) {
    ASSERT(3, 7 / 2);
    ASSERT(-3, -7 / 2);
    ASSERT(-3, 7 / -2);
    ASSERT(3, -7 / -2);
    ASSERT(1, 7 % 2);
    ASSERT(-1, -7 % 2);
    ASSERT(1, 7 % -2);
    ASSERT(-1, -7 % -2);
    ASSERT(0, 0 % 5);
    ASSERT_U(2147483647u, 4294967295u / 2u);
    ASSERT_U(1, 4294967295u % 2u);
    ASSERT_U(0x7FFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull / 2ull);
    ASSERT_U(1, 0xFFFFFFFFFFFFFFFFull % 2ull);
    ASSERT(-1, (long)(-1) / 1);
    ASSERT(-100000, -1000000000L / 10000);
    ASSERT(-2, -2 % 4);
    ASSERT(2, 6 % -4);
    int a = -17, b = 5;
    ASSERT(-3, a / b);
    ASSERT(-2, a % b);
    ASSERT(a, (a / b) * b + a % b);
    unsigned char c = 200, d = 7;
    ASSERT(28, c / d);
    ASSERT(4, c % d);
    short s = -300;
    ASSERT(-30, s / 10);
    ASSERT(0, s % 10);
    ASSERT(-6, (long)(-300) / 50);
    ASSERT(255, (unsigned char)(-1) / vone);
}

static void t_bitwise(void) {
    ASSERT(0x0C, 0x3C & 0x0F);
    ASSERT(0x3F, 0x3C | 0x0F);
    ASSERT(0x33, 0x3C ^ 0x0F);
    ASSERT(-1, ~0);
    ASSERT(0, ~-1);
    ASSERT(0xFF, ~0xFFFFFF00u);
    ASSERT_U(0xFFFFFFFFFFFFFFFFull, ~0ull);
    ASSERT(0x5678, (unsigned)0x12345678 & 0xFFFF);
    unsigned char uc = 0xA5;
    ASSERT(0x5A, (unsigned char)~uc);
    ASSERT(0x7F, (signed char)0x7F & 0xFF);
    ASSERT(1, (5 & 1) == 1);
    ASSERT(0, 0x80000000u & 0x7FFFFFFFu);
    ASSERT(-16, -16 & -8);
    ASSERT(-1, -16 | 15);
}

static void t_shifts(void) {
    ASSERT(16, 1 << 4);
    ASSERT(-16, -1 << 4);
    ASSERT(-4, -16 >> 2);
    ASSERT(-1, -1 >> 31);
    ASSERT(1, 0x80000000u >> 31);
    ASSERT(0x7FFFFFFF, 0xFFFFFFFFu >> 1);
    ASSERT_U(0x8000000000000000ull, 1ull << 63);
    ASSERT_U(1, 0x8000000000000000ull >> 63);
    ASSERT(-1, (long)0x8000000000000000ull >> 63);
    unsigned char c = 0x81;
    ASSERT(0x02, (unsigned char)(c << 1));
    ASSERT(0x40, c >> 1);
    signed char sc = -128;
    ASSERT(-64, sc >> 1);
    short sh = -1;
    ASSERT(0xFFFF, (unsigned short)(sh << 0));
    ASSERT(0x7FFF, (short)((unsigned short)sh >> 1));
    int n = 3;
    ASSERT(24, 3 << n);
    ASSERT(0, 3 >> (n + 2));
    ASSERT_U(0x100, 1ull << (vlong_big & 0) << 8);
    ASSERT(1, vone << 0);
    ASSERT(6, 3 * (vone << 1));
    unsigned long long x = 1;
    ASSERT_U(0x4000000000000000ull, x << 62);
    ASSERT_U(0x100000000ull, 1ull << 32);
}

static void t_inc_dec(void) {
    int i = 5;
    ASSERT(5, i++);
    ASSERT(6, i);
    ASSERT(7, ++i);
    ASSERT(7, i--);
    ASSERT(6, i);
    ASSERT(5, --i);
    unsigned char uc = 255;
    uc++;
    ASSERT(0, uc);
    signed char sc = -128;
    sc--;
    ASSERT(127, sc);
    long l = 10;
    ASSERT(10, l++ + 0);
    ASSERT(11, l);
    unsigned long long u = 0;
    u--;
    ASSERT_U(0xFFFFFFFFFFFFFFFFull, u);
    short s = 32767;
    s++;
    ASSERT(-32768, s);
}

static void t_compound(void) {
    int a = 10;
    a += 5; ASSERT(15, a);
    a -= 20; ASSERT(-5, a);
    a *= -3; ASSERT(15, a);
    a /= 4; ASSERT(3, a);
    a %= 2; ASSERT(1, a);
    a <<= 5; ASSERT(32, a);
    a >>= 3; ASSERT(4, a);
    a |= 3; ASSERT(7, a);
    a &= 5; ASSERT(5, a);
    a ^= 0xF; ASSERT(10, a);
    unsigned char c = 200;
    c += 100;
    ASSERT(44, c);
    c *= 3;
    ASSERT(132, c);
    short s = 1000;
    s *= 100;
    ASSERT((short)100000, s);
    unsigned int u = 0;
    u -= 1;
    ASSERT_U(0xFFFFFFFFu, u);
    long long ll = 1;
    ll <<= 40;
    ASSERT(1LL << 40, ll);
    ll >>= 38;
    ASSERT(4, ll);
}

static void t_unary(void) {
    ASSERT(-5, -(5));
    ASSERT(5, +(-5) * -1);
    ASSERT(0, !5 + !0 - 1);
    ASSERT(1, !0);
    ASSERT(0, !1);
    ASSERT(-1, ~0 & -1);
    ASSERT(-1, -neg(-1));
    unsigned int u = 1;
    ASSERT_U(0xFFFFFFFFu, -u);
    ASSERT(0x7FFFFFFF, -(-0x7FFFFFFF));
    ASSERT_U(0xFFFFFFFFFFFFFFFFull, -1ull);
    unsigned char c = 3;
    ASSERT(-3, -c);
    ASSERT_U(0xFFFFFFFFu, (unsigned)-(int)1);
    ASSERT(1, !(unsigned char)256);
}

static void t_promotions(void) {
    unsigned char a = 200, b = 100;
    ASSERT(300, a + b);
    ASSERT(-120, a - b - 220);
    ASSERT(20000, a * b / 1);
    ASSERT(1, (signed char)-1 < 0);
    unsigned short us = 0xFFFF;
    ASSERT(65535 * 2, us * 2);
    short s = -2;
    ASSERT(-4, s * 2);
    /* -1 converts to UINT_MAX when compared with an unsigned int */
    ASSERT(1, (-1 < 0u) == 0);
    ASSERT(1, -1 > 0u);
    ASSERT(0, (char)(unsigned char)0x100);
    ASSERT(-56, (signed char)200);
    ASSERT(200, (unsigned char)(signed char)200);
    /* long vs unsigned int: unsigned int fits in long on LP64 */
    long lv = -1;
    unsigned int uv = 1;
    ASSERT(1, lv < uv);
    ASSERT(0, lv + (long)uv);
    ASSERT_U(0xFFFFFFFFFFFFFFFFull, (unsigned long long)lv);
    ASSERT_U(0xFFFFFFFFu, (unsigned)lv);
    ASSERT_U(0xFFFFFFFEu, 0x7FFFFFFFu * (unsigned)vone * 2);
    char c1 = 100, c2 = 100;
    ASSERT(200, c1 + c2);
    ASSERT(1, 'b' - 'a');
}

static void t_wide_mixed(void) {
    long long big = 0x7FFFFFFFFFFFFFFFLL;
    ASSERT_U(0x8000000000000000ull, (unsigned long long)big + 1ull);
    ASSERT(-9223372036854775807LL - 1, -big - 1);
    ASSERT(0x123456789LL, vlong_big);
    ASSERT(0x23456789, (int)vlong_big);
    ASSERT(0x6789, (short)vlong_big);
    ASSERT(-119, (signed char)vlong_big);
    ASSERT(0x89, (unsigned char)vlong_big);
    ASSERT(1, vlong_big >> 32);
    ASSERT_U(1, (unsigned long long)vlong_big >> 32);
    ASSERT(0, (unsigned)(1ull << 32));
    ASSERT_U(0xFFFFFFFF00000000ull, (~0ull) << 32);
    ASSERT_U(0x00000000FFFFFFFFull, (~0ull) >> 32);
    ASSERT(-2147483648, -2147483647 - 1);
    ASSERT_U(2147483648u, 2147483648u);
    ASSERT(1, 3000000000u > 0);
}

static void t_constants(void) {
    ASSERT(0x7FFFFFFF, 2147483647);
    ASSERT(-2147483647 - 1, (-2147483647) - 1);
    ASSERT(255, 0xff);
    ASSERT(8, 010);
    ASSERT(1000000, 1000000L);
    ASSERT_U(4294967295u, 4294967295U);
    ASSERT_U(18446744073709551615ull, 18446744073709551615ULL);
    ASSERT(-1, -1LL);
    ASSERT(1, 'a' == 97);
    ASSERT(10, '\n');
    ASSERT(1, sizeof(char) == 1);
    ASSERT(0x7F, '\x7f');
    ASSERT(0x7FFFFFFFFFFFFFFFLL, 0x7fffffffffffffffLL);
}

static void t_runtime_vs_const(void) {
    int a = 1000, b = 7;
    ASSERT(142, a / b);
    ASSERT(6, a % b);
    ASSERT(7000, a * b);
    ASSERT(993, a - b * 1);
    ASSERT(1000000, a * 1000);
    ASSERT(-1000, -a);
    ASSERT(8, (a + b) % 7 + 2);
}

static void t_sign_ext(void) {
    unsigned char c = 0xFF;
    signed char sc = (signed char)c;
    ASSERT(-1, sc);
    ASSERT(-1, (int)(signed char)0xFF);
    ASSERT(255, (int)(unsigned char)0xFF);
    short s = (short)0x8000;
    ASSERT(-32768, s);
    ASSERT(0x8000, (unsigned short)s);
    ASSERT_U(0xFFFFFFFFFFFFFF80ull, (unsigned long long)(long long)(signed char)0x80);
    ASSERT_U(0x0000000000000080ull, (unsigned long long)(unsigned char)0x80);
    int i = -2;
    ASSERT_U(0xFFFFFFFFFFFFFFFEull, (unsigned long long)(long long)i);
    ASSERT_U(0xFFFFFFFEu, (unsigned)i);
    ASSERT(4294967294L, (long)(unsigned)i);
}

int main(void) {
    t_add_sub();
    t_mul();
    t_div_mod();
    t_bitwise();
    t_shifts();
    t_inc_dec();
    t_compound();
    t_unary();
    t_promotions();
    t_wide_mixed();
    t_constants();
    t_runtime_vs_const();
    t_sign_ext();
    printf("OK\n");
    return 0;
}
