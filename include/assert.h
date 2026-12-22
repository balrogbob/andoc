/* assert.h - the C library's header, with the assert(...) of C23. */
#include_next <assert.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L
#undef static_assert    /* a keyword */
#ifndef __STDC_VERSION_ASSERT_H__
#define __STDC_VERSION_ASSERT_H__ 202311L
#endif
/* The argument may have commas outside parentheses, as in a compound literal.
 * The expression is still one: assert(a, b) does not compile. */
#ifndef NDEBUG
#undef assert
#if defined(__ANDOC_WINDOWS__) && !defined(__ANDOC_POSIX__)
#define __ANDOC_ASSERT_FAIL(text) _assert(text, __FILE__, __LINE__)
#elif defined(__ANDROID__)
#define __ANDOC_ASSERT_FAIL(text) __assert2(__FILE__, __LINE__, __func__, text)
#else
#define __ANDOC_ASSERT_FAIL(text) __assert_fail(text, __FILE__, __LINE__, __func__)
#endif
#define assert(...)                                                             \
  (((void)sizeof(__andoc_assert_one(__VA_ARGS__)), (__VA_ARGS__))               \
       ? (void)0 : __ANDOC_ASSERT_FAIL(#__VA_ARGS__))
#ifndef _ANDOC_ASSERT_ONE
#define _ANDOC_ASSERT_ONE
static inline int __andoc_assert_one(_Bool x) { return x; }
#endif
#else
#undef assert
#define assert(...) ((void)0)
#endif
#endif
