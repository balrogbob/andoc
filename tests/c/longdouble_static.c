/* File-scope floating initializers folded from constant expressions.
 *
 * On aarch64 long double is IEEE binary128. The static initializers below are
 * folded at compile time and must carry the full 113-bit value, as gcc emits
 * them: 1.0L/3.0L rounded to 64 bits (the host x87 precision) makes g*3 != 1.
 * Decimal and hex literals must also be converted exactly (not via the host's
 * strtold, which keeps 64 bits on x86_64). The bit-exact checks run where long
 * double is binary128 (__LDBL_MANT_DIG__ == 113); the rest run everywhere. */
#include "test.h"

int memcmp(const void *a, const void *b, unsigned long n);

static long double g_third = 1.0L / 3.0L;
static long double g_third_x3 = (1.0L / 3.0L) * 3.0L;
static long double g_nested = (2.0L / 3.0L) - (1.0L / 3.0L);
static long double g_cond = 1.0L > 0.0L ? 1.0L / 7.0L : 2.0L;
static long double g_cast = (long double)(1.0 / 3.0);
static long double g_tenth = 0.1L;
static long double g_hexlit = 0x1.0000000000000000000000000001p0L;
static long double g_big = 1e4000L;
static double g_dthird = 1.0 / 3.0;
static float g_fthird = 1.0F / 3.0F;

static volatile long double vten = 10.0L, vone = 1.0L, vthree = 3.0L, vtwo = 2.0L, vseven = 7.0L;
static volatile double vdone = 1.0, vdthree = 3.0;
static volatile float vfone = 1.0F, vfthree = 3.0F;

static void t_static_fold(void) {
    long double r = vone / vthree;
    double dr = vdone / vdthree;
    float fr = vfone / vfthree;

    ASSERT_TRUE(memcmp(&g_dthird, &dr, 8) == 0);
    ASSERT_TRUE(memcmp(&g_fthird, &fr, 4) == 0);
    ASSERT_TRUE(g_dthird == dr);
    ASSERT_TRUE(g_cast == (long double)dr);

    {
        long double t = vone / vten;
        long double lit = 0.1L;   /* literal in code, not static data */
        ASSERT_TRUE(g_tenth == t);
        ASSERT_TRUE(lit == t);
        ASSERT_TRUE(g_tenth * 10.0L == 1.0L);
    }

#if __LDBL_MANT_DIG__ == 113
    {
        /* 0.1 in binary128: 0x3ffb999999999999999999999999999a */
        static const unsigned char tenth[16] = {
            0x9a, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99,
            0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0xfb, 0x3f};
        static const unsigned char hexlit[16] = {
            0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0x3f};
        volatile long double lit = 0.1L;
        long double big = 1.0L;
        for (int i = 0; i < 4000; i++)
            big *= vten;   /* not exact, so only compare loosely */
        ASSERT_TRUE(memcmp(&g_tenth, tenth, 16) == 0);
        ASSERT_TRUE(memcmp((void *)&lit, tenth, 16) == 0);
        ASSERT_TRUE(memcmp(&g_hexlit, hexlit, 16) == 0);
        ASSERT_TRUE(g_hexlit != 1.0L);
        ASSERT_TRUE(g_big / big > 0.999999L && g_big / big < 1.000001L);
    }
#endif

#if __LDBL_MANT_DIG__ == 113
    {
        long double x3 = r * 3.0L;
        long double nested = (vtwo / vthree) - r;
        long double seventh = vone / vseven;
        ASSERT_TRUE(memcmp(&g_third, &r, 16) == 0);
        ASSERT_TRUE(memcmp(&g_third_x3, &x3, 16) == 0);
        ASSERT_TRUE(memcmp(&g_nested, &nested, 16) == 0);
        ASSERT_TRUE(memcmp(&g_cond, &seventh, 16) == 0);
        ASSERT_TRUE(g_third * 3.0L == 1.0L);
    }
#endif
}

int main(void) {
    t_static_fold();
    printf("OK\n");
    return 0;
}
