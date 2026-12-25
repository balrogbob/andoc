// Common definitions of andoc++'s standard library.
#ifndef _AC_CONFIG_H
#define _AC_CONFIG_H

// andoc++ accepts C++17 also with -std=c++11 and c++14; other compilers do not.
#if __cplusplus < 201703L && !defined(__ANDOC__)
#error "this library needs C++17 or later"
#endif

// What a program instantiates of the library is its own: not exported.
#ifdef __ANDOC__
#define __AC_BEGIN namespace std { inline namespace __ac __attribute__((visibility("hidden"))) {
#else
#define __AC_BEGIN namespace std { inline namespace __ac {
#endif
#define __AC_END }}

#if __cplusplus > 201703L
#define __AC_CXX20 1
#define __AC_CONSTEXPR20 constexpr
#else
#define __AC_CXX20 0
#define __AC_CONSTEXPR20
#endif

// Without exceptions a try block just runs and its handler is never taken.
#if defined(__cpp_exceptions)
#define __AC_TRY try
#define __AC_CATCH_ALL catch (...)
#define __AC_RETHROW throw
#else
#define __AC_TRY if constexpr (true)
#define __AC_CATCH_ALL else
#define __AC_RETHROW ((void)0)
#endif

// The global names come with every header, which programs rely on.
#include <stddef.h>

namespace std {
using size_t = __SIZE_TYPE__;
using ptrdiff_t = __PTRDIFF_TYPE__;
using nullptr_t = decltype(nullptr);
}

#endif
