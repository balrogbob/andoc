// Pointers to members in the initializer of a static member of the same class.
// flags: -std=c++20
#include <tuple>
template <class T, class C> struct F {
  const char *n;
  T C::*p;
  long lo, hi;
};
template <class T, class C> constexpr F<T, C> integer(const char *n, T C::*p, long lo, long hi) {
  return {n, p, lo, hi};
}
struct O {
  static constexpr long MAX = 7;
  long c;
  long d;
  static constexpr std::tuple FIELDS{integer("c", &O::c, 1, MAX), integer("d", &O::d, 1, MAX)};
};
int main() {
  O o{4, 5};
  return o.*std::get<1>(O::FIELDS).p - 5;
}
