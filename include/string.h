/* string.h - the C library's header and what C23 adds to it. */
#include_next <string.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_STRING_H)
#define _ANDOC_C23_STRING_H
#ifndef __STDC_VERSION_STRING_H__
#define __STDC_VERSION_STRING_H__ 202311L
#endif

#define __need_size_t
#include <stddef.h>

/* In libandoc_c23 when the C library has none. */
void *memset_explicit(void *, int, size_t);
void *memccpy(void *restrict, const void *restrict, int, size_t);
char *strdup(const char *);
char *strndup(const char *, size_t);

/* The search functions return a pointer to const for one (C23 7.26.5.1). */
#define __ANDOC_QCHAR(s, call)                                                  \
  _Generic(0 ? (s) : (void *)1, const void *: (const char *)(call), default: (call))
#undef memchr
#undef strchr
#undef strpbrk
#undef strrchr
#undef strstr
#define memchr(s, c, n)                                                         \
  _Generic(0 ? (s) : (void *)1, const void *: (const void *)memchr(s, c, n),    \
           default: memchr(s, c, n))
#define strchr(s, c) __ANDOC_QCHAR(s, strchr(s, c))
#define strpbrk(s, accept) __ANDOC_QCHAR(s, strpbrk(s, accept))
#define strrchr(s, c) __ANDOC_QCHAR(s, strrchr(s, c))
#define strstr(s, find) __ANDOC_QCHAR(s, strstr(s, find))
#endif
