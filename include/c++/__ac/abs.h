// The overloads of abs.
#ifndef _AC_ABS_H
#define _AC_ABS_H

#include <__ac/config.h>
// Not include_next: -isystem may put the C library in front of this directory.
// Not the C++ wrapper, which includes this file: __AC_C_STDLIB tells the
// wrapper to be only the C header.
#define __AC_C_STDLIB
#include <stdlib.h>
#undef __AC_C_STDLIB

__AC_BEGIN

using ::abs;
inline long abs(long x) noexcept { return __builtin_labs(x); }
inline long long abs(long long x) noexcept { return __builtin_llabs(x); }
inline constexpr float abs(float x) noexcept { return __builtin_fabsf(x); }
inline constexpr double abs(double x) noexcept { return __builtin_fabs(x); }
inline constexpr long double abs(long double x) noexcept { return __builtin_fabsl(x); }

__AC_END

#endif
