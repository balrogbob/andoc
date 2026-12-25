#include <stdio.h>
template <class F, class T> auto has(F f, T t, int) -> decltype(f(t), true) { return true; }
template <class F, class T> bool has(F, T, long) { return false; }
template <class... F> struct ov : F... {
  using F::operator()...;
};
template <class... F> ov(F...) -> ov<F...>;
int main() {
  auto deref = [](auto x) -> decltype(*x) { return *x; };
  int i = 9;
  printf("%d %d\n", has(deref, &i, 0), has(deref, i, 0));
  ov o{[](int) { return 1; }, [](auto) { return 2; }, [](const char *) { return 3; }};
  printf("%d %d %d\n", o(1), o(1.0), o("x"));
  auto v = [](auto &&...a) { return [&](auto f) { return f(a...); }; };
  printf("%d\n", v(1, 2)([](auto a, auto b) { return a * 10 + b; }));
}
