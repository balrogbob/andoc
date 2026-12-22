/* stdarg.h - variable argument lists on top of the compiler builtins.
 *
 * Defining __need___va_list before including this header (as glibc and
 * Bionic do) only provides __gnuc_va_list. */

#ifndef _ANDOC_GNUC_VA_LIST_DEFINED
#define _ANDOC_GNUC_VA_LIST_DEFINED
typedef __builtin_va_list __gnuc_va_list;
#endif

#if defined(__need___va_list)
#undef __need___va_list
#else
#ifndef _ANDOC_STDARG_H
#define _ANDOC_STDARG_H
typedef __builtin_va_list va_list;
#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L
#define __STDC_VERSION_STDARG_H__ 202311L
/* only the first argument counts (C23 7.16.1.4) */
#define va_start(v, ...) __builtin_va_start(v)
#else
#define va_start(v, ...) __builtin_va_start(v, ##__VA_ARGS__)
#endif
#define va_end(v) __builtin_va_end(v)
#define va_arg(v, type) __builtin_va_arg(v, type)
#define va_copy(dest, src) __builtin_va_copy(dest, src)
#endif
#endif
