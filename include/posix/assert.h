/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* assert.h - may be included more than once; NDEBUG is re-evaluated. */
#include <features.h>
#undef assert
#undef __ASSERT_FUNCTION
#ifdef __cplusplus
extern "C" {
#endif
void __assert_fail(const char *expr, const char *file, unsigned int line, const char *func)
    __attribute__((noreturn));
void __assert(const char *expr, const char *file, int line) __attribute__((noreturn));
#ifdef __cplusplus
}
#endif
#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define __ASSERT_FUNCTION __func__
#define assert(e) ((e) ? (void)0 : __assert_fail(#e, __FILE__, __LINE__, __ASSERT_FUNCTION))
#endif
#ifndef static_assert
#if !defined(__cplusplus)
#define static_assert _Static_assert
#endif
#endif
