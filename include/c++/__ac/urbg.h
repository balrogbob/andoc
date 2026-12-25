// A uniform integer from a uniform random bit generator.
#ifndef _AC_URBG_H
#define _AC_URBG_H

#include <__ac/config.h>

__AC_BEGIN
namespace __detail {

// Uniform in [0, max].
template<class G>
unsigned long long __uniform_bits(G& g, unsigned long long max) {
  using U = unsigned long long;
  const U lo = G::min(), range = U(G::max()) - lo;
  if (range == max)
    return U(g()) - lo;
  if (range > max) {
    // Reject the values past the last whole multiple of max + 1.
    U scale = range / (max + 1);
    U limit = scale * (max + 1);
    U r;
    do
      r = U(g()) - lo;
    while (r >= limit);
    return r / scale;
  }
  // Too narrow: one draw for the high digits, one for the low ones.
  for (;;) {
    U high = __uniform_bits(g, max / (range + 1)) * (range + 1);
    U r = high + (U(g()) - lo);
    if (r >= high && r <= max)
      return r;
  }
}

}
__AC_END

#endif
