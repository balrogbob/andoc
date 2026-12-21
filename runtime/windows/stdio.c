/* stdio.c - the formatted I/O functions for native Windows.
 *
 * ucrtbase.dll does not export printf, sprintf, scanf and friends under their
 * standard names. It exports the engines behind them, __stdio_common_v*, and
 * the functions here are the standard entry points on top of those. They are
 * real functions, so &printf works.
 *
 * Options (the first argument of the engines):
 *   0x0002 _CRT_INTERNAL_PRINTF_STANDARD_SNPRINTF_BEHAVIOR: snprintf-family
 *          results follow C99 (the would-be length, always terminated).
 * The C99 length modifiers (%zu, %jd, %lld, %hhd, ...) are standard in ucrt's
 * printf engine, so no extra option is needed. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define PRINTF_STANDARD_SNPRINTF 0x0002ULL

typedef unsigned long long crt_options;

/* ucrt engines (exported by ucrtbase.dll) */
int __stdio_common_vfprintf(crt_options, FILE *, const char *, void *, va_list);
int __stdio_common_vsprintf(crt_options, char *, size_t, const char *, void *, va_list);
int __stdio_common_vsnprintf_s(crt_options, char *, size_t, size_t, const char *, void *,
                               va_list);
int __stdio_common_vfscanf(crt_options, FILE *, const char *, void *, va_list);
int __stdio_common_vsscanf(crt_options, const char *, size_t, const char *, void *, va_list);
int __stdio_common_vfwprintf(crt_options, FILE *, const wchar_t *, void *, va_list);
int __stdio_common_vswprintf(crt_options, wchar_t *, size_t, const wchar_t *, void *, va_list);
int __stdio_common_vsnwprintf_s(crt_options, wchar_t *, size_t, size_t, const wchar_t *,
                                void *, va_list);
int __stdio_common_vfwscanf(crt_options, FILE *, const wchar_t *, void *, va_list);
int __stdio_common_vswscanf(crt_options, const wchar_t *, size_t, const wchar_t *, void *,
                            va_list);

/* "no buffer limit" for the unbounded forms (vsprintf, sscanf) */
#define NO_LIMIT ((size_t)-1)

/* ---- narrow output ---- */

int vfprintf(FILE *stream, const char *format, va_list arg) {
  return __stdio_common_vfprintf(0, stream, format, NULL, arg);
}

int vprintf(const char *format, va_list arg) {
  return __stdio_common_vfprintf(0, stdout, format, NULL, arg);
}

int vsprintf(char *s, const char *format, va_list arg) {
  return __stdio_common_vsprintf(0, s, NO_LIMIT, format, NULL, arg);
}

int vsnprintf(char *s, size_t n, const char *format, va_list arg) {
  return __stdio_common_vsprintf(PRINTF_STANDARD_SNPRINTF, s, n, format, NULL, arg);
}

int fprintf(FILE *stream, const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vfprintf(0, stream, format, NULL, ap);
  va_end(ap);
  return r;
}

int printf(const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vfprintf(0, stdout, format, NULL, ap);
  va_end(ap);
  return r;
}

int sprintf(char *s, const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vsprintf(0, s, NO_LIMIT, format, NULL, ap);
  va_end(ap);
  return r;
}

int snprintf(char *s, size_t n, const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vsprintf(PRINTF_STANDARD_SNPRINTF, s, n, format, NULL, ap);
  va_end(ap);
  return r;
}

/* ---- narrow input ---- */

int vfscanf(FILE *stream, const char *format, va_list arg) {
  return __stdio_common_vfscanf(0, stream, format, NULL, arg);
}

int vscanf(const char *format, va_list arg) {
  return __stdio_common_vfscanf(0, stdin, format, NULL, arg);
}

int vsscanf(const char *s, const char *format, va_list arg) {
  return __stdio_common_vsscanf(0, s, NO_LIMIT, format, NULL, arg);
}

int fscanf(FILE *stream, const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vfscanf(0, stream, format, NULL, ap);
  va_end(ap);
  return r;
}

int scanf(const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vfscanf(0, stdin, format, NULL, ap);
  va_end(ap);
  return r;
}

int sscanf(const char *s, const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vsscanf(0, s, NO_LIMIT, format, NULL, ap);
  va_end(ap);
  return r;
}

/* ---- wide output ---- */

int vfwprintf(FILE *stream, const wchar_t *format, va_list arg) {
  return __stdio_common_vfwprintf(0, stream, format, NULL, arg);
}

int vwprintf(const wchar_t *format, va_list arg) {
  return __stdio_common_vfwprintf(0, stdout, format, NULL, arg);
}

/* C11 7.29.2.7: unlike snprintf, swprintf returns a negative value when the
   output (plus the terminator) does not fit in n wide characters. The
   standard-snprintf mode returns the would-be length and always terminates. */
int vswprintf(wchar_t *s, size_t n, const wchar_t *format, va_list arg) {
  int r = __stdio_common_vswprintf(PRINTF_STANDARD_SNPRINTF, s, n, format, NULL, arg);
  return r >= 0 && (size_t)r >= n ? -1 : r;
}

int fwprintf(FILE *stream, const wchar_t *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vfwprintf(0, stream, format, NULL, ap);
  va_end(ap);
  return r;
}

int wprintf(const wchar_t *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vfwprintf(0, stdout, format, NULL, ap);
  va_end(ap);
  return r;
}

int swprintf(wchar_t *s, size_t n, const wchar_t *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = vswprintf(s, n, format, ap);
  va_end(ap);
  return r;
}

/* ---- wide input ---- */

int vfwscanf(FILE *stream, const wchar_t *format, va_list arg) {
  return __stdio_common_vfwscanf(0, stream, format, NULL, arg);
}

int vwscanf(const wchar_t *format, va_list arg) {
  return __stdio_common_vfwscanf(0, stdin, format, NULL, arg);
}

int vswscanf(const wchar_t *s, const wchar_t *format, va_list arg) {
  return __stdio_common_vswscanf(0, s, NO_LIMIT, format, NULL, arg);
}

int fwscanf(FILE *stream, const wchar_t *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vfwscanf(0, stream, format, NULL, ap);
  va_end(ap);
  return r;
}

int wscanf(const wchar_t *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vfwscanf(0, stdin, format, NULL, ap);
  va_end(ap);
  return r;
}

int swscanf(const wchar_t *s, const wchar_t *format, ...) {
  va_list ap;
  va_start(ap, format);
  int r = __stdio_common_vswscanf(0, s, NO_LIMIT, format, NULL, ap);
  va_end(ap);
  return r;
}
