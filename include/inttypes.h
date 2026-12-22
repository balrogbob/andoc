/* inttypes.h - the C library's header and what C23 adds to it. */
#include_next <inttypes.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_INTTYPES_H)
#define _ANDOC_C23_INTTYPES_H
#ifndef __STDC_VERSION_INTTYPES_H__
#define __STDC_VERSION_INTTYPES_H__ 202311L
#endif

#define __ANDOC_LL "ll"
#define __ANDOC_FAST8 ""
#define __ANDOC_FAST8S "hh"
#if INT_FAST16_MAX == 0x7fff
#define __ANDOC_FAST16 ""
#define __ANDOC_FAST16S "h"
#elif INT_FAST16_MAX == 0x7fffffff
#define __ANDOC_FAST16 ""
#define __ANDOC_FAST16S ""
#else
#define __ANDOC_FAST16 "ll"
#define __ANDOC_FAST16S "ll"
#endif
#if INT_FAST32_MAX == 0x7fffffff
#define __ANDOC_FAST32 ""
#define __ANDOC_FAST32S ""
#else
#define __ANDOC_FAST32 "ll"
#define __ANDOC_FAST32S "ll"
#endif
#define __ANDOC_FAST64 "ll"
#define __ANDOC_FAST64S "ll"
#undef PRIb8
#undef PRIbLEAST8
#undef PRIb16
#undef PRIbLEAST16
#undef PRIb32
#undef PRIbLEAST32
#undef PRIb64
#undef PRIbLEAST64
#undef PRIbFAST8
#undef PRIbFAST16
#undef PRIbFAST32
#undef PRIbFAST64
#undef PRIbMAX
#undef PRIbPTR
#undef PRIB8
#undef PRIBLEAST8
#undef PRIB16
#undef PRIBLEAST16
#undef PRIB32
#undef PRIBLEAST32
#undef PRIB64
#undef PRIBLEAST64
#undef PRIBFAST8
#undef PRIBFAST16
#undef PRIBFAST32
#undef PRIBFAST64
#undef PRIBMAX
#undef PRIBPTR
#undef SCNb8
#undef SCNbLEAST8
#undef SCNb16
#undef SCNbLEAST16
#undef SCNb32
#undef SCNbLEAST32
#undef SCNb64
#undef SCNbLEAST64
#undef SCNbFAST8
#undef SCNbFAST16
#undef SCNbFAST32
#undef SCNbFAST64
#undef SCNbMAX
#undef SCNbPTR
#define PRIb8 "b"
#define PRIbLEAST8 "b"
#define PRIb16 "b"
#define PRIbLEAST16 "b"
#define PRIb32 "b"
#define PRIbLEAST32 "b"
#define PRIb64 __ANDOC_LL "b"
#define PRIbLEAST64 __ANDOC_LL "b"
#define PRIbFAST8 __ANDOC_FAST8 "b"
#define PRIbFAST16 __ANDOC_FAST16 "b"
#define PRIbFAST32 __ANDOC_FAST32 "b"
#define PRIbFAST64 __ANDOC_FAST64 "b"
#define PRIbMAX __ANDOC_LL "b"
#define PRIbPTR __ANDOC_LL "b"
#define PRIB8 "B"
#define PRIBLEAST8 "B"
#define PRIB16 "B"
#define PRIBLEAST16 "B"
#define PRIB32 "B"
#define PRIBLEAST32 "B"
#define PRIB64 __ANDOC_LL "B"
#define PRIBLEAST64 __ANDOC_LL "B"
#define PRIBFAST8 __ANDOC_FAST8 "B"
#define PRIBFAST16 __ANDOC_FAST16 "B"
#define PRIBFAST32 __ANDOC_FAST32 "B"
#define PRIBFAST64 __ANDOC_FAST64 "B"
#define PRIBMAX __ANDOC_LL "B"
#define PRIBPTR __ANDOC_LL "B"
#define SCNb8 "hhb"
#define SCNbLEAST8 "hhb"
#define SCNb16 "hb"
#define SCNbLEAST16 "hb"
#define SCNb32 "b"
#define SCNbLEAST32 "b"
#define SCNb64 __ANDOC_LL "b"
#define SCNbLEAST64 __ANDOC_LL "b"
#define SCNbFAST8 __ANDOC_FAST8S "b"
#define SCNbFAST16 __ANDOC_FAST16S "b"
#define SCNbFAST32 __ANDOC_FAST32S "b"
#define SCNbFAST64 __ANDOC_FAST64S "b"
#define SCNbMAX __ANDOC_LL "b"
#define SCNbPTR __ANDOC_LL "b"

/* The 0b prefix for bases 0 and 2. */
/* glibc 2.38 and later choose these functions themselves. */
#if !defined(__GLIBC_USE_C2X_STRTOL) && !defined(__GLIBC_USE_C23_STRTOL)
intmax_t strtoimax(const char *restrict, char **restrict, int) __asm__("__andoc_c23_strtoll");
uintmax_t strtoumax(const char *restrict, char **restrict, int) __asm__("__andoc_c23_strtoull");
intmax_t wcstoimax(const __WCHAR_TYPE__ *restrict, __WCHAR_TYPE__ **restrict, int)
    __asm__("__andoc_c23_wcstoll");
uintmax_t wcstoumax(const __WCHAR_TYPE__ *restrict, __WCHAR_TYPE__ **restrict, int)
    __asm__("__andoc_c23_wcstoull");
#endif
#endif
