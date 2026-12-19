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
#define va_start(v, ...) __builtin_va_start(v, ##__VA_ARGS__)
#define va_end(v) __builtin_va_end(v)
#define va_arg(v, type) __builtin_va_arg(v, type)
#define va_copy(dest, src) __builtin_va_copy(dest, src)
#endif
#endif
