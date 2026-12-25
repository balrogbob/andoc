// An explicit copy constructor copies in direct initialization only.
// flags: -std=c++20
#include <cstdio>
#include <type_traits>
struct E {
  int n = 1;
  E() = default;
  explicit E(const E &e) : n(e.n + 1) {}
};
struct M { E e; };
void f(E);
E &&x();
const E &c();
template<class T> concept takes = requires { f(x()); };
template<class T> concept makes = requires(T t) { new T; T(t); T{t}; };
static_assert(!takes<E> && !std::is_convertible_v<E, E> && !std::is_convertible_v<const E &, E>);
static_assert(makes<E> && std::is_constructible_v<E, E> && std::is_convertible_v<M, M>);
// `new` of a const object needs an initializer, unless a constructor makes it.
struct K { int a; };
template<class T> concept news = requires { new T; };
static_assert(news<int> && !news<const int> && !news<const K> && news<const E>);
int main() {
  E a;
  E b(a), d{b};
  M m{E()}, k = m;
  auto by_copy = [a, z = E(d)] { return a.n * 100 + z.n; };
  printf("%d %d %d %d\n", b.n, d.n, k.e.n, by_copy());
  try { throw E(); } catch (const E &e) { printf("%d\n", e.n); }
  printf("%d\n", (new const E)->n + *new const int(4));
}
