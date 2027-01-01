// flags: -std=c++20
// An empty member has no bytes of its own: zeroing it, or copying it, must leave
// what shares its address alone.
#include <cstdio>
struct E {}; struct F { F() = default; int k() { return 1; } };
struct S { int x = 511; [[no_unique_address]] E e{}; };
struct T { int x; [[no_unique_address]] F f; T(int v) : x(v), f() {} };
template <class U> struct Holder { long a; [[no_unique_address]] U u = U(); };
template <class U> struct Last { U u; int v; Last(int v) : v(v) { u = U(); } };
struct D : E { int q; D(int q) : E(), q(q) {} D(const D &o) : E(o), q(o.q) {} };
int main() {
  Last<F> l(65535); D d(4095), d2(d); E &e = d2; e = E(); printf("%d %d\n", l.v, d2.q); S s; T t(1023); Holder<E> h{0x7ff}; printf("%d %d %d %lx %d\n", s.x, t.x, t.f.k(), h.a, (int)sizeof(S)); }
