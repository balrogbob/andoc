// flags: -std=c++20
#include <cstdio>
#include <type_traits>
template <class T, class U>
concept same = std::is_same_v<T, U>;
template <class T>
concept C = requires(T a, const T &b) {
  typename T::type;
  { a.f() } -> same<int>;
  { b.g() } noexcept;
  requires sizeof(T) == 1;
  a == b;
};
struct A {
  using type = int;
  int f();
  void g() const noexcept;
  bool operator==(const A &) const;
};
struct B {
  using type = int;
  int f();
  void g() const;
  bool operator==(const B &) const;
};
template <class T> int k(T) {
  if constexpr (requires(T t) {
                  t.f();
                  t + 1;
                })
    return 1;
  else if constexpr (requires { requires C<T>; })
    return 2;
  else
    return 3;
}
int main() { printf("%d %d %d %d %d\n", C<A>, C<B>, C<int>, k(A()), k(B())); }
