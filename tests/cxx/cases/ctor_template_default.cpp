// A class whose only constructors are templates has no implicit default
// constructor; one that inherits them has.
#include <type_traits>
extern "C" int printf(const char *, ...);
struct A { int v; A(int x) : v(x) {} };
template<class T> struct P { template<class U = T, int = 0> P() : v(1) {} template<class U> P(U, U) : v(2) {} T v; };
struct D : P<A> { using P::P; int k = 7; };
struct E : P<A> {};
struct N { template<class U> N(U) {} };
struct H { template<class U> H(U) {} H() = default; int k = 4; };
struct I : H { using H::H; };
static_assert(!std::is_default_constructible<N>::value && std::is_default_constructible<I>::value, "");
static_assert(std::is_default_constructible<P<A>>::value && std::is_default_constructible<E>::value, "");

// A constructor written in the class hides an inherited one with its parameters.
struct S { int n; S(const int &s) : n(s) {} S(int, int) : n(9) {} };
struct T : S { using S::S; T(const int &s) : S(s + 1) {} };
struct U : S { U(const int &s) : S(s + 2) {} using S::S; };

int main() {
  P<A> p; D d, d2(1, 1); E e; I i;
  printf("%d %d %d %d %d %d\n", p.v.v, d.v.v, d.k, d2.v.v, e.v.v, i.k);
  T t(1), t2(1, 1); U u(1);
  printf("%d %d %d\n", t.n, t2.n, u.n);
}
