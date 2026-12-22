/* stdlib.h - the C library's header and what C23 adds to it. */
#include_next <stdlib.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_STDLIB_H)
#define _ANDOC_C23_STDLIB_H
#ifndef __STDC_VERSION_STDLIB_H__
#define __STDC_VERSION_STDLIB_H__ 202311L
#endif

#define __need_size_t
#include <stddef.h>

/* In libandoc_c23 when the C library has none. */
void free_sized(void *, size_t);
void free_aligned_sized(void *, size_t, size_t);
size_t memalignment(const void *);
void *aligned_alloc(size_t, size_t);
int strfromd(char *restrict, size_t, const char *restrict, double);
int strfromf(char *restrict, size_t, const char *restrict, float);
int strfroml(char *restrict, size_t, const char *restrict, long double);

/* once_flag and call_once are in <stdlib.h> too since C23. */
#ifndef ONCE_FLAG_INIT
#if defined(__ANDOC_WINDOWS__) && !defined(__ANDOC_POSIX__)
#define ONCE_FLAG_INIT {0}
typedef struct { void *__state; } once_flag;
#elif defined(__GLIBC__) && !defined(__ANDOC_POSIX__)
#include <bits/pthreadtypes.h>
#define ONCE_FLAG_INIT __ONCE_FLAG_INIT
typedef __once_flag once_flag;
#elif defined(__ANDOC_POSIX__)
#include <bits/pthreadtypes.h>
#define ONCE_FLAG_INIT {0}
typedef pthread_once_t once_flag;
#else    /* pthread_once_t of Bionic */
#define ONCE_FLAG_INIT 0
typedef int once_flag;
#endif
void call_once(once_flag *, void (*)(void));
#endif

#undef bsearch
#define bsearch(key, base, n, size, compare)                                    \
  _Generic(0 ? (base) : (void *)1,                                              \
           const void *: (const void *)bsearch(key, base, n, size, compare),    \
           default: bsearch(key, base, n, size, compare))

/* The 0b prefix for bases 0 and 2. */
/* glibc 2.38 and later choose these functions themselves. */
#if !defined(__GLIBC_USE_C2X_STRTOL) && !defined(__GLIBC_USE_C23_STRTOL)
long strtol(const char *restrict, char **restrict, int) __asm__("__andoc_c23_strtol");
long long strtoll(const char *restrict, char **restrict, int) __asm__("__andoc_c23_strtoll");
unsigned long strtoul(const char *restrict, char **restrict, int) __asm__("__andoc_c23_strtoul");
unsigned long long strtoull(const char *restrict, char **restrict, int)
    __asm__("__andoc_c23_strtoull");
#endif
#endif
