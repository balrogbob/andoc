#include <cstdio>
template <int I, class T> struct leaf {
  T t;
  template <class U> constexpr leaf(int, U &&u) : t(static_cast<U &&>(u)) {}
};
template <int... I> struct seq {};
struct tag {};
template <class S, class... T> struct impl;
template <int... I, class... T> struct impl<seq<I...>, T...> : leaf<I, T>... {
  template <class... U> constexpr impl(tag, U &&...u) : leaf<I, T>(0, static_cast<U &&>(u))... {}
};
template <class... T> struct init : T... {
  int n;
  init(const T &...t) : T(t)..., n(sizeof...(T)) {}
};
struct A {
  int a;
};
struct B {
  int b;
};
int main() {
  impl<seq<0, 1>, int, double> i(tag(), 1, 2.5);
  printf("%d %g\n", i.leaf<0, int>::t, static_cast<leaf<1, double> &>(i).t);
  init<A, B> x(A{1}, B{2});
  printf("%d %d %d\n", x.a, x.b, x.n);
}
