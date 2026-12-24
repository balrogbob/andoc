// The number of one bits.
#ifndef _AC_POPCOUNT_H
#define _AC_POPCOUNT_H

#include <__ac/config.h>

__AC_BEGIN
namespace __detail {

constexpr int __popcount(unsigned long long x) noexcept {
  // Without the instruction gcc calls a function of libgcc.
#if defined(__x86_64__) && !defined(__POPCNT__) && !defined(__clang__)
  x -= (x >> 1) & 0x5555555555555555u;
  x = (x & 0x3333333333333333u) + ((x >> 2) & 0x3333333333333333u);
  x = (x + (x >> 4)) & 0x0f0f0f0f0f0f0f0fu;
  return static_cast<int>((x * 0x0101010101010101u) >> 56);
#else
  return __builtin_popcountll(x);
#endif
}

}
__AC_END

#endif
