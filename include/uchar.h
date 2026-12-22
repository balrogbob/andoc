/* uchar.h - the C library's header and what C23 adds to it. */
#include_next <uchar.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_UCHAR_H)
#define _ANDOC_C23_UCHAR_H
#ifndef __STDC_VERSION_UCHAR_H__
#define __STDC_VERSION_UCHAR_H__ 202311L
#endif

typedef unsigned char char8_t;
/* In libandoc_c23 when the C library has none. */
size_t mbrtoc8(char8_t *restrict, const char *restrict, size_t, mbstate_t *restrict);
size_t c8rtomb(char *restrict, char8_t, mbstate_t *restrict);
#endif
