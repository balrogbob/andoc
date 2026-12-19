/* File-scope floating initializers folded from constant expressions.
 *
 * On aarch64 long double is IEEE binary128. The static initializers below are
 * folded at compile time and must carry the full 113-bit value, as gcc emits
 * them: 1.0L/3.0L rounded to 64 bits (the host x87 precision) makes g*3 != 1.
 * The bit-exact checks are aarch64-only; the double and float checks run on
 * every target. */
#include "test.h"

int memcmp(const void *a, const void *b, unsigned long n);

static long double g_third = 1.0L / 3.0L;
static long double g_third_x3 = (1.0L / 3.0L) * 3.0L;
static long double g_nested = (2.0L / 3.0L) - (1.0L / 3.0L);
static long double g_cond = 1.0L > 0.0L ? 1.0L / 7.0L : 2.0L;
static long double g_cast = (long double)(1.0 / 3.0);
static double g_dthird = 1.0 / 3.0;
static float g_fthird = 1.0F / 3.0F;

static volatile long double vone = 1.0L, vthree = 3.0L, vtwo = 2.0L, vseven = 7.0L;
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

#if defined(__aarch64__)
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
