// flags: -std=c++20
#include <cstdio>
#include <type_traits>
template <class T>
concept small = sizeof(T) <= 4;
template <class T>
concept arith = std::is_arithmetic_v<T> || __is_enum(T);
template <class T, class U>
concept same = __is_same(T, U) && __is_same(U, T);
template <class T>
concept sa = small<T> && arith<T>;
namespace N {
template <class T>
concept has_x = requires(T t) {
  t.x;
  { t.f() } -> same<int>;
  typename T::type;
  requires sizeof(T) > 2;
  { t.f() } noexcept;
};
} // namespace N
struct A {
  int x;
  int f() noexcept;
  using type = int;
};
struct B {
  int x;
  long f() noexcept;
  using type = int;
};
struct C {
  int x;
  int f();
  using type = int;
};
template <small T> int f(T) { return 1; }
template <class T> int f(T) { return 2; }
template <sa T> int f(T) { return 3; }
template <class T>
  requires arith<T>
int g(T) {
  return 1;
}
template <class T>
  requires(!arith<T>)
int g(T) {
  return 2;
}
template <class T>
int h(T t)
  requires requires { t.x; }
{
  return 1;
}
template <class T> int h(T) { return 2; }
template <class T> struct S {
  static const int v = 0;
};
template <class T>
  requires small<T>
struct S<T> {
  static const int v = 1;
};
template <sa T> struct S<T> {
  static const int v = 2;
};
template <class T> struct S<T *> {
  static const int v = 3;
};
template <same<int> T = int> T k(T a) { return a; }
template <same<int>... Ts> int m(Ts... t) { return sizeof...(t); }
template <class... Ts> int m(Ts...) { return -1; }
static_assert(N::has_x<A> && !N::has_x<B> && !N::has_x<C> && !N::has_x<int>);
static_assert(requires { sizeof(int); });
template <class T>
constexpr bool inc = requires(T a) {
  ++a;
  a + 1;
};
static_assert(inc<int> && inc<int *> && !inc<A>);
int main() {
  printf("%d %d %d\n", f(1), f(1.0), f(A()));
  printf("%d %d %d %d\n", g(1), g(A()), h(A()), h(3));
  printf("%d %d %d %d\n", S<int>::v, S<double>::v, S<A>::v, S<int *>::v);
  printf("%d %d %d\n", k(3), m(1, 2), m(1, 2.0));
}
