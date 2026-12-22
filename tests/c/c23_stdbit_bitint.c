/* The type-generic functions of <stdbit.h> on _BitInt of standard widths. */
#define __ANDOC_TEST_STDBIT_FALLBACK 1
#include <stdbit.h>
#include "test.h"

#define T(W)                                                                             \
    static void t##W(void) {                                                             \
        unsigned _BitInt(W) one = 1, x = 5, m = -1;                                      \
        ASSERT(W - 3, stdc_leading_zeros(x));                                            \
        ASSERT(W, stdc_leading_ones(m));                                                 \
        ASSERT(0, stdc_trailing_zeros(x));                                               \
        ASSERT(W, stdc_trailing_ones(m));                                                \
        ASSERT(1, stdc_first_leading_zero(x));                                           \
        ASSERT(W - 2, stdc_first_leading_one(x));                                        \
        ASSERT(2, stdc_first_trailing_zero(x));                                          \
        ASSERT(1, stdc_first_trailing_one(x));                                           \
        ASSERT(W - 2, stdc_count_zeros(x));                                              \
        ASSERT(2, stdc_count_ones(x));                                                   \
        ASSERT(1, stdc_has_single_bit(one));                                             \
        ASSERT(3, stdc_bit_width(x));                                                    \
        ASSERT(4, stdc_bit_floor(x));                                                    \
        ASSERT(8, stdc_bit_ceil(x));                                                     \
        ASSERT(1, _Generic(stdc_bit_ceil(x), unsigned _BitInt(W): 1, default: 0));       \
        ASSERT(1, _Generic(stdc_bit_floor(x), unsigned _BitInt(W): 1, default: 0));      \
    }
T(8)
T(16)
T(32)
T(64)

int main(void) {
    t8();
    t16();
    t32();
    t64();
    printf("OK\n");
    return 0;
}
