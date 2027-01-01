/* assert.h - assert() on top of ucrt's _wassert (asserts are compiled out
 * when NDEBUG is defined, as in C11 7.2). */
#ifndef _ANDOC_WIN_ASSERT_H
#define _ANDOC_WIN_ASSERT_H

#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define assert(e) ((e) ? (void)0 : _assert(#e, __FILE__, __LINE__))
#endif

#ifndef __cplusplus
#define static_assert _Static_assert
#endif

#ifdef __cplusplus
extern "C" {
#endif
void _assert(const char *message, const char *file, unsigned line);
#ifdef __cplusplus
}
#endif

#endif
