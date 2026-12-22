/* stdio.h - the C library's header and what C23 adds to it. */
#include_next <stdio.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_STDIO_H)
#define _ANDOC_C23_STDIO_H
#ifndef __STDC_VERSION_STDIO_H__
#define __STDC_VERSION_STDIO_H__ 202311L
#endif

#ifndef _PRINTF_NAN_LEN_MAX
#define _PRINTF_NAN_LEN_MAX 4
#endif

/* %b, %B, %wN and %wfN, and the 0b prefix for scanf's %i: ucrt and Bionic
 * before API level 34 do not know them, and the POSIX layer's scanf accepts
 * the prefix only for C23 programs. */
#define __need___va_list
#include <stdarg.h>
#if (defined(__ANDOC_WINDOWS__) && !defined(__ANDOC_POSIX__)) || \
    (defined(__ANDROID__) && __ANDROID_API__ < 34)
int printf(const char *restrict, ...) __asm__("__andoc_c23_printf");
int fprintf(FILE *restrict, const char *restrict, ...) __asm__("__andoc_c23_fprintf");
int sprintf(char *restrict, const char *restrict, ...) __asm__("__andoc_c23_sprintf");
int snprintf(char *restrict, size_t, const char *restrict, ...) __asm__("__andoc_c23_snprintf");
int vprintf(const char *restrict, __gnuc_va_list) __asm__("__andoc_c23_vprintf");
int vfprintf(FILE *restrict, const char *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vfprintf");
int vsprintf(char *restrict, const char *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vsprintf");
int vsnprintf(char *restrict, size_t, const char *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vsnprintf");
#endif
#if defined(__ANDOC_WINDOWS__) || (defined(__ANDROID__) && __ANDROID_API__ < 34)
int scanf(const char *restrict, ...) __asm__("__andoc_c23_scanf");
int fscanf(FILE *restrict, const char *restrict, ...) __asm__("__andoc_c23_fscanf");
int sscanf(const char *restrict, const char *restrict, ...) __asm__("__andoc_c23_sscanf");
int vscanf(const char *restrict, __gnuc_va_list) __asm__("__andoc_c23_vscanf");
int vfscanf(FILE *restrict, const char *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vfscanf");
int vsscanf(const char *restrict, const char *restrict, __gnuc_va_list)
    __asm__("__andoc_c23_vsscanf");
#endif
#endif
