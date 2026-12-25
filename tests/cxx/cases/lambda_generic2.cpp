#include <stdio.h>
struct S {
  int v = 3;
  int get() const { return v; }
  auto f() {
    return [this](auto x) { return x + v + get(); };
  }
  auto g() {
    return [=](auto x) {
      v += x;
      return get();
    };
  }
  auto h() {
    return [*this](auto x) { return x + v; };
  }
};
template <class T> struct B {
  T t;
  template <class U> auto m(U u) {
    return [&](auto x) {
      T y = t;
      U z = u;
      return y + z + x;
    }(1);
  }
};
template <class... T> auto packs(T... t) {
  return [t...](auto x) { return (x + ... + t); }(1);
}
template <class... T> auto packs2(T... t) {
  return [&](auto x) { return (x + ... + t); }(1);
}
template <class... T> auto packs3(T... t) {
  return [&t...](auto x) { return (x * ... * t); }(2);
}
template <class T> auto vt = [](T a, auto b) { return a + b; };
auto glob = [](auto x) {
  static int n;
  return n += x;
};
inline auto ig = [](auto x) { return x; };
struct M {
  int (*p)(int) = nullptr;
  decltype(glob) g = glob;
};
int main() {
  S s;
  printf("%d\n", s.f()(1));
  printf("%d\n", s.g()(2));
  printf("%d\n", s.h()(1));
  B<double> b{1.5};
  printf("%g\n", b.m(2));
  printf("%d %d %d\n", packs(1, 2, 3), packs2(4, 5), packs3(4, 5));
  printf("%g %d %d %d\n", vt<double>(1, 2.5), glob(1), 0, glob(1.0) == 1);
  constexpr auto sq = [](auto x) { return x * x; };
  static_assert(sq(4) == 16);
  int a[sq(3)];
  printf("%zu\n", sizeof a);
  const int N = 4;
  auto n = [](auto x) { return x + N; };
  printf("%d %zu\n", n(1), sizeof n);
  auto n2 = [&](auto x) {
    const int &r = N;
    return x + r;
  };
  printf("%d\n", n2(1));
}
