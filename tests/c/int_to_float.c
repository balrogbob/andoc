/* 64-bit integer to float conversion must round once, straight to float.
 * Rounding through double first gives a different answer for values such
 * as 2^54 + 2^30 + 1 (the low bit is lost in the double, then the float
 * rounds to even).  Checked with constants the optimizer folds and with
 * values only known at run time. */
#include "test.h"
#include <string.h>

static unsigned bits(float f) { unsigned b; memcpy(&b, &f, 4); return b; }

__attribute__((noinline)) static long opaque_l(long x) { return x; }
__attribute__((noinline)) static unsigned long opaque_ul(unsigned long x) { return x; }

int main(void) {
    /* Folded constants. */
    long c = 18014399583223809L;                 /* 2^54 + 2^30 + 1 */
    ASSERT_U(0x5a800001u, bits((float)c));
    ASSERT_U(0xda800001u, bits((float)-c));
    unsigned long u = 0x8000008000000001UL;      /* 2^63 + 2^39 + 1 */
    ASSERT_U(0x5f000001u, bits((float)u));
    double d = (float)c;                         /* through float, then widened */
    ASSERT_U(0x5a800001u, bits((float)d));

    /* Run-time values. */
    ASSERT_U(0x5a800001u, bits((float)opaque_l(c)));
    ASSERT_U(0xda800001u, bits((float)opaque_l(-c)));
    ASSERT_U(0x5f000001u, bits((float)opaque_ul(u)));
    printf("OK\n");
    return 0;
}
