/* stdbit.h - C23 7.18 bit and byte utilities.
 *
 * If the C library provides <stdbit.h> (searched after this directory), that
 * one is used. Otherwise (for example Bionic, which has no stdbit.h) the
 * complete implementation below is provided. The implementation is built on
 * the __builtin_clz/ctz/popcount families, which AndoC lowers to single
 * hardware instructions.
 *
 * Defining __ANDOC_TEST_STDBIT_FALLBACK forces the built-in implementation
 * (used by tests/c/c23_stdbit.c to exercise it on a host with a stdbit.h).
 */
#if __has_include_next(<stdbit.h>) && !defined(__ANDOC_TEST_STDBIT_FALLBACK)
#include_next <stdbit.h>
#else

#ifndef __ANDOC_STDBIT_H
#define __ANDOC_STDBIT_H

#include <stdbool.h>

#define __STDC_VERSION_STDBIT_H__ 202311L

/* Byte order constants: the values are those of __ORDER_*_ENDIAN__. */
#define __STDC_ENDIAN_LITTLE__ 1234
#define __STDC_ENDIAN_BIG__ 4321
#define __STDC_ENDIAN_NATIVE__ __BYTE_ORDER__

/* Primitives. The __builtin_*z forms are undefined for 0, so each is guarded.
 * The 64-bit forms serve unsigned long and unsigned long long. */
static inline unsigned int __andoc_stdbit_clz32(unsigned int x) {
    return x ? (unsigned int)__builtin_clz(x) : 32u;
}
static inline unsigned int __andoc_stdbit_clz64(unsigned long long x) {
    return x ? (unsigned int)__builtin_clzll(x) : 64u;
}
static inline unsigned int __andoc_stdbit_ctz32(unsigned int x) {
    return x ? (unsigned int)__builtin_ctz(x) : 32u;
}
static inline unsigned int __andoc_stdbit_ctz64(unsigned long long x) {
    return x ? (unsigned int)__builtin_ctzll(x) : 64u;
}
static inline unsigned int __andoc_stdbit_pop32(unsigned int x) {
    return (unsigned int)__builtin_popcount(x);
}
static inline unsigned int __andoc_stdbit_pop64(unsigned long long x) {
    return (unsigned int)__builtin_popcountll(x);
}

/* Stamps out the fourteen 7.18 functions for one unsigned type.
 *   sfx: name suffix (uc, us, ui, ul, ull)   T: the unsigned type
 *   W: its width in bits                     WT: the type the primitives use
 *   CLZ, CTZ, POP: the primitives for WT.
 * Arguments are widened to WT and results are corrected for the width of T. */
#define __ANDOC_STDBIT_DEFINE(sfx, T, W, WT, CLZ, CTZ, POP)                             \
    static inline unsigned int stdc_leading_zeros_##sfx(T x) {                          \
        return CLZ((WT)x) - (unsigned int)(sizeof(WT) * 8 - (W));                       \
    }                                                                                   \
    static inline unsigned int stdc_leading_ones_##sfx(T x) {                           \
        return CLZ((WT)(T)~x) - (unsigned int)(sizeof(WT) * 8 - (W));                   \
    }                                                                                   \
    static inline unsigned int stdc_trailing_zeros_##sfx(T x) {                         \
        return (T)x == 0 ? (unsigned int)(W) : CTZ((WT)x);                              \
    }                                                                                   \
    static inline unsigned int stdc_trailing_ones_##sfx(T x) {                          \
        return (T)~x == 0 ? (unsigned int)(W) : CTZ((WT)(T)~x);                         \
    }                                                                                   \
    static inline unsigned int stdc_first_leading_zero_##sfx(T x) {                     \
        return (T)~x == 0 ? 0u : stdc_leading_ones_##sfx(x) + 1u;                       \
    }                                                                                   \
    static inline unsigned int stdc_first_leading_one_##sfx(T x) {                      \
        return (T)x == 0 ? 0u : stdc_leading_zeros_##sfx(x) + 1u;                       \
    }                                                                                   \
    static inline unsigned int stdc_first_trailing_zero_##sfx(T x) {                    \
        return (T)~x == 0 ? 0u : stdc_trailing_ones_##sfx(x) + 1u;                      \
    }                                                                                   \
    static inline unsigned int stdc_first_trailing_one_##sfx(T x) {                     \
        return (T)x == 0 ? 0u : stdc_trailing_zeros_##sfx(x) + 1u;                      \
    }                                                                                   \
    static inline unsigned int stdc_count_zeros_##sfx(T x) {                            \
        return (unsigned int)(W) - POP((WT)x);                                          \
    }                                                                                   \
    static inline unsigned int stdc_count_ones_##sfx(T x) {                             \
        return POP((WT)x);                                                              \
    }                                                                                   \
    static inline bool stdc_has_single_bit_##sfx(T x) {                                 \
        return (T)x != 0 && ((T)x & (T)(x - 1)) == 0;                                   \
    }                                                                                   \
    static inline unsigned int stdc_bit_width_##sfx(T x) {                              \
        return (unsigned int)(W) - stdc_leading_zeros_##sfx(x);                         \
    }                                                                                   \
    static inline T stdc_bit_floor_##sfx(T x) {                                         \
        return (T)x == 0 ? (T)0 : (T)((WT)1 << (stdc_bit_width_##sfx(x) - 1));         \
    }                                                                                   \
    /* Smallest power of two >= x. When that power is not representable in T     \
     * the standard leaves the result undefined; here it is 0. */                      \
    static inline T stdc_bit_ceil_##sfx(T x) {                                          \
        return (T)x <= 1 ? (T)1                                                         \
             : stdc_bit_width_##sfx((T)(x - 1)) == (unsigned int)(W) ? (T)0             \
             : (T)((WT)1 << stdc_bit_width_##sfx((T)(x - 1)));                          \
    }

__ANDOC_STDBIT_DEFINE(uc, unsigned char, 8, unsigned int,
                      __andoc_stdbit_clz32, __andoc_stdbit_ctz32, __andoc_stdbit_pop32)
__ANDOC_STDBIT_DEFINE(us, unsigned short, 16, unsigned int,
                      __andoc_stdbit_clz32, __andoc_stdbit_ctz32, __andoc_stdbit_pop32)
__ANDOC_STDBIT_DEFINE(ui, unsigned int, 32, unsigned int,
                      __andoc_stdbit_clz32, __andoc_stdbit_ctz32, __andoc_stdbit_pop32)
__ANDOC_STDBIT_DEFINE(ul, unsigned long, (__SIZEOF_LONG__ * 8), unsigned long long,
                      __andoc_stdbit_clz64, __andoc_stdbit_ctz64, __andoc_stdbit_pop64)
__ANDOC_STDBIT_DEFINE(ull, unsigned long long, 64, unsigned long long,
                      __andoc_stdbit_clz64, __andoc_stdbit_ctz64, __andoc_stdbit_pop64)

#undef __ANDOC_STDBIT_DEFINE

/* Type-generic forms: dispatch on the unsigned standard type of the argument. */
#define __ANDOC_STDBIT_GENERIC(name, x)                                                 \
    _Generic((x),                                                                       \
        unsigned char: name##_uc,                                                       \
        unsigned short: name##_us,                                                      \
        unsigned int: name##_ui,                                                        \
        unsigned long: name##_ul,                                                       \
        unsigned long long: name##_ull,                                                 \
        unsigned _BitInt(8): name##_uc,                                                 \
        unsigned _BitInt(16): name##_us,                                                \
        unsigned _BitInt(32): name##_ui,                                                \
        unsigned _BitInt(64): name##_ull)(x)

/* The results of these two have the type of the operand. */
#define __ANDOC_STDBIT_BITINT(W, sfx)                                                   \
    static inline unsigned _BitInt(W) __andoc_stdbit_floor##W(unsigned _BitInt(W) x) {  \
        return stdc_bit_floor_##sfx(x);                                                 \
    }                                                                                   \
    static inline unsigned _BitInt(W) __andoc_stdbit_ceil##W(unsigned _BitInt(W) x) {   \
        return stdc_bit_ceil_##sfx(x);                                                  \
    }
__ANDOC_STDBIT_BITINT(8, uc)
__ANDOC_STDBIT_BITINT(16, us)
__ANDOC_STDBIT_BITINT(32, ui)
__ANDOC_STDBIT_BITINT(64, ull)
#undef __ANDOC_STDBIT_BITINT
#define __ANDOC_STDBIT_GENERIC_T(name, x)                                               \
    _Generic((x),                                                                       \
        unsigned char: stdc_bit_##name##_uc,                                            \
        unsigned short: stdc_bit_##name##_us,                                           \
        unsigned int: stdc_bit_##name##_ui,                                             \
        unsigned long: stdc_bit_##name##_ul,                                            \
        unsigned long long: stdc_bit_##name##_ull,                                      \
        unsigned _BitInt(8): __andoc_stdbit_##name##8,                                  \
        unsigned _BitInt(16): __andoc_stdbit_##name##16,                                \
        unsigned _BitInt(32): __andoc_stdbit_##name##32,                                \
        unsigned _BitInt(64): __andoc_stdbit_##name##64)(x)

#define stdc_leading_zeros(x) __ANDOC_STDBIT_GENERIC(stdc_leading_zeros, x)
#define stdc_leading_ones(x) __ANDOC_STDBIT_GENERIC(stdc_leading_ones, x)
#define stdc_trailing_zeros(x) __ANDOC_STDBIT_GENERIC(stdc_trailing_zeros, x)
#define stdc_trailing_ones(x) __ANDOC_STDBIT_GENERIC(stdc_trailing_ones, x)
#define stdc_first_leading_zero(x) __ANDOC_STDBIT_GENERIC(stdc_first_leading_zero, x)
#define stdc_first_leading_one(x) __ANDOC_STDBIT_GENERIC(stdc_first_leading_one, x)
#define stdc_first_trailing_zero(x) __ANDOC_STDBIT_GENERIC(stdc_first_trailing_zero, x)
#define stdc_first_trailing_one(x) __ANDOC_STDBIT_GENERIC(stdc_first_trailing_one, x)
#define stdc_count_zeros(x) __ANDOC_STDBIT_GENERIC(stdc_count_zeros, x)
#define stdc_count_ones(x) __ANDOC_STDBIT_GENERIC(stdc_count_ones, x)
#define stdc_has_single_bit(x) __ANDOC_STDBIT_GENERIC(stdc_has_single_bit, x)
#define stdc_bit_width(x) __ANDOC_STDBIT_GENERIC(stdc_bit_width, x)
#define stdc_bit_floor(x) __ANDOC_STDBIT_GENERIC_T(floor, x)
#define stdc_bit_ceil(x) __ANDOC_STDBIT_GENERIC_T(ceil, x)

#endif /* __ANDOC_STDBIT_H */
#endif
