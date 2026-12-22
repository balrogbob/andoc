/* stdint.h - fixed-width integer types (C11 7.18). The libc's own stdint.h
 * is used when it exists (glibc and Bionic both have one); otherwise the
 * types come from andoc's predefined __INT*_TYPE__ and __*_MAX__ macros. */
#ifndef _ANDOC_STDINT_H
#define _ANDOC_STDINT_H

#if defined(__has_include_next)
#if __has_include_next(<stdint.h>)
#include_next <stdint.h>
#define _ANDOC_STDINT_FROM_LIBC 1
#endif
#endif

#ifndef _ANDOC_STDINT_FROM_LIBC

typedef __INT8_TYPE__ int8_t;
typedef __INT16_TYPE__ int16_t;
typedef __INT32_TYPE__ int32_t;
typedef __INT64_TYPE__ int64_t;
typedef __UINT8_TYPE__ uint8_t;
typedef __UINT16_TYPE__ uint16_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT64_TYPE__ uint64_t;

typedef __INT_LEAST8_TYPE__ int_least8_t;
typedef __INT_LEAST16_TYPE__ int_least16_t;
typedef __INT_LEAST32_TYPE__ int_least32_t;
typedef __INT_LEAST64_TYPE__ int_least64_t;
typedef __UINT_LEAST8_TYPE__ uint_least8_t;
typedef __UINT_LEAST16_TYPE__ uint_least16_t;
typedef __UINT_LEAST32_TYPE__ uint_least32_t;
typedef __UINT_LEAST64_TYPE__ uint_least64_t;

typedef __INT_FAST8_TYPE__ int_fast8_t;
typedef __INT_FAST16_TYPE__ int_fast16_t;
typedef __INT_FAST32_TYPE__ int_fast32_t;
typedef __INT_FAST64_TYPE__ int_fast64_t;
typedef __UINT_FAST8_TYPE__ uint_fast8_t;
typedef __UINT_FAST16_TYPE__ uint_fast16_t;
typedef __UINT_FAST32_TYPE__ uint_fast32_t;
typedef __UINT_FAST64_TYPE__ uint_fast64_t;

typedef __INTPTR_TYPE__ intptr_t;
typedef __UINTPTR_TYPE__ uintptr_t;
typedef __INTMAX_TYPE__ intmax_t;
typedef __UINTMAX_TYPE__ uintmax_t;

#define INT8_MIN (-__INT8_MAX__ - 1)
#define INT8_MAX __INT8_MAX__
#define INT16_MIN (-__INT16_MAX__ - 1)
#define INT16_MAX __INT16_MAX__
#define INT32_MIN (-__INT32_MAX__ - 1)
#define INT32_MAX __INT32_MAX__
#define INT64_MIN (-__INT64_MAX__ - 1)
#define INT64_MAX __INT64_MAX__
#define UINT8_MAX __UINT8_MAX__
#define UINT16_MAX __UINT16_MAX__
#define UINT32_MAX __UINT32_MAX__
#define UINT64_MAX __UINT64_MAX__

#define INT_LEAST8_MIN INT8_MIN
#define INT_LEAST8_MAX INT8_MAX
#define INT_LEAST16_MIN INT16_MIN
#define INT_LEAST16_MAX INT16_MAX
#define INT_LEAST32_MIN INT32_MIN
#define INT_LEAST32_MAX INT32_MAX
#define INT_LEAST64_MIN INT64_MIN
#define INT_LEAST64_MAX INT64_MAX
#define UINT_LEAST8_MAX UINT8_MAX
#define UINT_LEAST16_MAX UINT16_MAX
#define UINT_LEAST32_MAX UINT32_MAX
#define UINT_LEAST64_MAX UINT64_MAX

#define INT_FAST8_MIN (-__INT_FAST8_MAX__ - 1)
#define INT_FAST8_MAX __INT_FAST8_MAX__
#define INT_FAST16_MIN (-__INT_FAST16_MAX__ - 1)
#define INT_FAST16_MAX __INT_FAST16_MAX__
#define INT_FAST32_MIN (-__INT_FAST32_MAX__ - 1)
#define INT_FAST32_MAX __INT_FAST32_MAX__
#define INT_FAST64_MIN (-__INT_FAST64_MAX__ - 1)
#define INT_FAST64_MAX __INT_FAST64_MAX__
#define UINT_FAST8_MAX __UINT_FAST8_MAX__
#define UINT_FAST16_MAX __UINT_FAST16_MAX__
#define UINT_FAST32_MAX __UINT_FAST32_MAX__
#define UINT_FAST64_MAX __UINT_FAST64_MAX__

#define INTPTR_MIN (-__INTPTR_MAX__ - 1)
#define INTPTR_MAX __INTPTR_MAX__
#define UINTPTR_MAX __UINTPTR_MAX__
#define INTMAX_MIN (-__INTMAX_MAX__ - 1)
#define INTMAX_MAX __INTMAX_MAX__
#define UINTMAX_MAX __UINTMAX_MAX__
#define PTRDIFF_MIN (-__PTRDIFF_MAX__ - 1)
#define PTRDIFF_MAX __PTRDIFF_MAX__
#define SIZE_MAX __SIZE_MAX__
#define SIG_ATOMIC_MIN (-__INT_MAX__ - 1)
#define SIG_ATOMIC_MAX __INT_MAX__
#define WCHAR_MIN __WCHAR_MIN__
#define WCHAR_MAX __WCHAR_MAX__
#define WINT_MIN __WINT_MIN__
#define WINT_MAX __WINT_MAX__

#define INT8_C(c) __INT8_C(c)
#define INT16_C(c) __INT16_C(c)
#define INT32_C(c) __INT32_C(c)
#define INT64_C(c) __INT64_C(c)
#define UINT8_C(c) __UINT8_C(c)
#define UINT16_C(c) __UINT16_C(c)
#define UINT32_C(c) __UINT32_C(c)
#define UINT64_C(c) __UINT64_C(c)
#define INTMAX_C(c) __INTMAX_C(c)
#define UINTMAX_C(c) __UINTMAX_C(c)

#endif /* !_ANDOC_STDINT_FROM_LIBC */

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L
#define __STDC_VERSION_STDINT_H__ 202311L
/* The widths are defined here even when the libc has them. */
#undef INT8_WIDTH
#undef UINT8_WIDTH
#undef INT_LEAST8_WIDTH
#undef UINT_LEAST8_WIDTH
#undef INT16_WIDTH
#undef UINT16_WIDTH
#undef INT_LEAST16_WIDTH
#undef UINT_LEAST16_WIDTH
#undef INT32_WIDTH
#undef UINT32_WIDTH
#undef INT_LEAST32_WIDTH
#undef UINT_LEAST32_WIDTH
#undef INT64_WIDTH
#undef UINT64_WIDTH
#undef INT_LEAST64_WIDTH
#undef UINT_LEAST64_WIDTH
#undef INT_FAST8_WIDTH
#undef UINT_FAST8_WIDTH
#undef INT_FAST16_WIDTH
#undef UINT_FAST16_WIDTH
#undef INT_FAST32_WIDTH
#undef UINT_FAST32_WIDTH
#undef INT_FAST64_WIDTH
#undef UINT_FAST64_WIDTH
#undef INTPTR_WIDTH
#undef UINTPTR_WIDTH
#undef INTMAX_WIDTH
#undef UINTMAX_WIDTH
#undef PTRDIFF_WIDTH
#undef SIZE_WIDTH
#undef SIG_ATOMIC_WIDTH
#undef WCHAR_WIDTH
#undef WINT_WIDTH
#define INT8_WIDTH 8
#define UINT8_WIDTH 8
#define INT_LEAST8_WIDTH 8
#define UINT_LEAST8_WIDTH 8
#define INT16_WIDTH 16
#define UINT16_WIDTH 16
#define INT_LEAST16_WIDTH 16
#define UINT_LEAST16_WIDTH 16
#define INT32_WIDTH 32
#define UINT32_WIDTH 32
#define INT_LEAST32_WIDTH 32
#define UINT_LEAST32_WIDTH 32
#define INT64_WIDTH 64
#define UINT64_WIDTH 64
#define INT_LEAST64_WIDTH 64
#define UINT_LEAST64_WIDTH 64
#if INT_FAST8_MAX == 0x7f
#define INT_FAST8_WIDTH 8
#elif INT_FAST8_MAX == 0x7fff
#define INT_FAST8_WIDTH 16
#elif INT_FAST8_MAX == 0x7fffffff
#define INT_FAST8_WIDTH 32
#else
#define INT_FAST8_WIDTH 64
#endif
#define UINT_FAST8_WIDTH INT_FAST8_WIDTH
#if INT_FAST16_MAX == 0x7f
#define INT_FAST16_WIDTH 8
#elif INT_FAST16_MAX == 0x7fff
#define INT_FAST16_WIDTH 16
#elif INT_FAST16_MAX == 0x7fffffff
#define INT_FAST16_WIDTH 32
#else
#define INT_FAST16_WIDTH 64
#endif
#define UINT_FAST16_WIDTH INT_FAST16_WIDTH
#if INT_FAST32_MAX == 0x7f
#define INT_FAST32_WIDTH 8
#elif INT_FAST32_MAX == 0x7fff
#define INT_FAST32_WIDTH 16
#elif INT_FAST32_MAX == 0x7fffffff
#define INT_FAST32_WIDTH 32
#else
#define INT_FAST32_WIDTH 64
#endif
#define UINT_FAST32_WIDTH INT_FAST32_WIDTH
#if INT_FAST64_MAX == 0x7f
#define INT_FAST64_WIDTH 8
#elif INT_FAST64_MAX == 0x7fff
#define INT_FAST64_WIDTH 16
#elif INT_FAST64_MAX == 0x7fffffff
#define INT_FAST64_WIDTH 32
#else
#define INT_FAST64_WIDTH 64
#endif
#define UINT_FAST64_WIDTH INT_FAST64_WIDTH
#define INTPTR_WIDTH 64
#define UINTPTR_WIDTH 64
#define INTMAX_WIDTH 64
#define UINTMAX_WIDTH 64
#define PTRDIFF_WIDTH 64
#define SIZE_WIDTH 64
#define SIG_ATOMIC_WIDTH 32
#if WCHAR_MAX == 0xffff
#define WCHAR_WIDTH 16
#else
#define WCHAR_WIDTH 32
#endif
#if WINT_MAX == 0xffff
#define WINT_WIDTH 16
#else
#define WINT_WIDTH 32
#endif
#endif

#endif
