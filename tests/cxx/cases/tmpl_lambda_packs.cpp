#include <cstdio>
#include <utility>
#include <tuple>
template <class... T> int sum(T... t) { return (0 + ... + t); }
template <class... T> int a(T... t) {
  auto l = [t...] { return sum(t...); };
  auto m = [&t...] { return (0 + ... + t); };
  auto k = [=] { return sum(t...); };
  auto q = [&] { return (t + ... + 0); };
  return l() * 1000 + m() + k() + q();
}
template <class F, class... A> auto bindf(F f, A... a) {
  return [f, a...](auto... b) { return f(a..., b...); };
}
template <class... T> int n(T... t) {
  return [&](auto... u) { return [&, t...] { return sum(t..., u...); }(); }(t...);
}
int main() {
  printf("%d %d %d %d\n", a(1, 2, 3), a(),
         bindf([](int x, int y, int z) { return x * 100 + y * 10 + z; }, 1, 2)(3), n(4, 5));
}
