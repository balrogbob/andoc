// flags: -std=c++20
#include <cstdio>
#include <type_traits>
template <class T>
concept integral = std::is_integral_v<T>;
template <class T, class U>
concept same = __is_same(T, U);
void p(auto x) { printf("%d\n", (int)sizeof(x)); }
int q(integral auto a, auto... r) { return a + sizeof...(r); }
int q(auto a, auto... r) { return -1; }
auto s(same<int> auto *a) -> same<int> auto { return *a; }
template <class T> int t(T a, auto b) { return sizeof(a) * 10 + sizeof(b); }
struct X {
  int f(auto x) { return sizeof(x); }
  static int g(integral auto x) { return 1; }
  static int g(auto x) { return 2; }
  int h(auto x) const;
  friend int fr(X, auto y) { return y; }
  X() {}
  X(int, auto z) : v(sizeof(z)) {}
  int v = 0;
  decltype(auto) o(auto &&x) { return (x); }
  int operator+(auto y) { return y; }
};
int X::h(auto x) const { return x + 1; }
int main() {
  p('a');
  p(1.0);
  printf("%d %d %d\n", q(1), q(1, 2, 3), q(1.0, 2));
  int i = 5;
  integral auto z = s(&i);
  const integral auto &zr = z;
  printf("%d %d\n", z + zr, t(1, 'a'));
  X x;
  printf("%d %d %d %d %d %d %d %d\n", x.f('a'), X::g(1), X::g(1.0), x.h(3), fr(x, 9), X(1, 2.0).v, x.o(i),
         x + 4);
  auto l = []<class T>(T a, integral auto b)
    requires(sizeof(T) > 1)
  { return a + b; };
  printf("%d\n", l(3, 4));
  auto l2 = [](same<int> auto x) { return x; };
  printf("%d %d\n", l2(3), requires { l2(3); });
}
