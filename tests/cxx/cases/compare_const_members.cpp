// Defaulted comparisons of classes with members that are const, or have no
// default constructor.
// flags: -std=c++20
#include <compare>
#include <stdio.h>
template<int N, class T> struct Measure {
  T v;
  constexpr Measure(T t) : v(t) {}
  bool operator==(Measure const other) const { return v == other.v; }
};
struct A {
  Measure<1, int> const a;
  int const b;
  char const* const p;
  bool operator==(A const&) const = default;
};
struct B : A {
  const int c;
  B(int x, int y) : A{x, y, nullptr}, c(x) {}
  bool operator==(const B&) const = default;
};
struct C {
  const int a;
  const char c;
  auto operator<=>(const C&) const = default;
};
struct D {
  int& r;
  bool operator==(const D&) const = default;
};
template<class T> concept Equal = requires(const T& t) { t == t; };
static_assert(Equal<A> && Equal<B> && Equal<C> && !Equal<D>);
static_assert(C{1, 'a'} < C{1, 'b'});
int main() {
  A a{1, 2, nullptr}, b{1, 2, nullptr}, c{1, 3, nullptr};
  printf("%d %d %d\n", a == b, a == c, a != c);
  B d(1, 2), e(1, 2), f(2, 2);
  printf("%d %d\n", d == e, d == f);
}
