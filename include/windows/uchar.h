/* uchar.h - UTF-16 and UTF-32 conversions (C11 7.28). ucrt exports the
 * mbrtoc16 family. char16_t and char32_t come from the compiler. */
#ifndef _ANDOC_WIN_UCHAR_H
#define _ANDOC_WIN_UCHAR_H

#include "_mscrt.h"
#include <stddef.h>
#include <wchar.h>
#include <stdint.h>

#if defined(__cplusplus)   // keywords
#elif defined(__CHAR16_TYPE__)
typedef __CHAR16_TYPE__ char16_t;
typedef __CHAR32_TYPE__ char32_t;
#else
typedef uint_least16_t char16_t;
typedef uint_least32_t char32_t;
#endif

#ifdef __cplusplus
extern "C" {
#endif

size_t mbrtoc16(char16_t *pc16, const char *s, size_t n, mbstate_t *ps);
size_t c16rtomb(char *s, char16_t c16, mbstate_t *ps);
size_t mbrtoc32(char32_t *pc32, const char *s, size_t n, mbstate_t *ps);
size_t c32rtomb(char *s, char32_t c32, mbstate_t *ps);

#ifdef __cplusplus
}
#endif

#endif
