/* wchar.h - the C library's header and what C23 adds to it. */
#include_next <wchar.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_WCHAR_H)
#define _ANDOC_C23_WCHAR_H
#ifndef __STDC_VERSION_WCHAR_H__
#define __STDC_VERSION_WCHAR_H__ 202311L
#endif

#define __need_size_t
#define __need_wchar_t
#include <stddef.h>
#define __need___va_list
#include <stdarg.h>

/* The search functions return a pointer to const for one (C23 7.31.4.6.1). */
#define __ANDOC_QWCHAR(s, call)                                                 \
  _Generic(0 ? (s) : (void *)1, const void *: (const wchar_t *)(call), default: (call))
#undef wcschr
#undef wcspbrk
#undef wcsrchr
#undef wcsstr
#undef wmemchr
#define wcschr(s, c) __ANDOC_QWCHAR(s, wcschr(s, c))
#define wcspbrk(s, accept) __ANDOC_QWCHAR(s, wcspbrk(s, accept))
#define wcsrchr(s, c) __ANDOC_QWCHAR(s, wcsrchr(s, c))
#define wcsstr(s, find) __ANDOC_QWCHAR(s, wcsstr(s, find))
#define wmemchr(s, c, n) __ANDOC_QWCHAR(s, wmemchr(s, c, n))

/* The 0b prefix for bases 0 and 2. */
/* glibc 2.38 and later choose these functions themselves. */
#if !defined(__GLIBC_USE_C2X_STRTOL) && !defined(__GLIBC_USE_C23_STRTOL)
long wcstol(const wchar_t *restrict, wchar_t **restrict, int) __asm__("__andoc_c23_wcstol");
long long wcstoll(const wchar_t *restrict, wchar_t **restrict, int)
    __asm__("__andoc_c23_wcstoll");
unsigned long wcstoul(const wchar_t *restrict, wchar_t **restrict, int)
    __asm__("__andoc_c23_wcstoul");
unsigned long long wcstoull(const wchar_t *restrict, wchar_t **restrict, int)
    __asm__("__andoc_c23_wcstoull");
#endif

/* As in <stdio.h>. */
#if (defined(__ANDOC_WINDOWS__) && !defined(__ANDOC_POSIX__)) || \
    (defined(__ANDROID__) && __ANDROID_API__ < 34)
#include <stdio.h>
int wprintf(const wchar_t *restrict, ...) __asm__("__andoc_c23_wprintf");
int fwprintf(FILE *restrict, const wchar_t *restrict, ...) __asm__("__andoc_c23_fwprintf");
int swprintf(wchar_t *restrict, size_t, const wchar_t *restrict, ...)
    __asm__("__andoc_c23_swprintf");
int vwprintf(const wchar_t *restrict, __gnuc_va_list) __asm__("__andoc_c23_vwprintf");
int vfwprintf(FILE *restrict, const wchar_t *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vfwprintf");
int vswprintf(wchar_t *restrict, size_t, const wchar_t *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vswprintf");
int wscanf(const wchar_t *restrict, ...) __asm__("__andoc_c23_wscanf");
int fwscanf(FILE *restrict, const wchar_t *restrict, ...) __asm__("__andoc_c23_fwscanf");
int vwscanf(const wchar_t *restrict, __gnuc_va_list) __asm__("__andoc_c23_vwscanf");
int vfwscanf(FILE *restrict, const wchar_t *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vfwscanf");
#endif
#if defined(__ANDOC_WINDOWS__) || (defined(__ANDROID__) && __ANDROID_API__ < 34)
int swscanf(const wchar_t *restrict, const wchar_t *restrict, ...)
    __asm__("__andoc_c23_swscanf");
int vswscanf(const wchar_t *restrict, const wchar_t *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vswscanf");
#endif
#endif
