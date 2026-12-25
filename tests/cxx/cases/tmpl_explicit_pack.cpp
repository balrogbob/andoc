#include <cstdio>
#include <type_traits>
#include <cstddef>
struct M {};
struct A {};
struct A2 : A {};
template <class... Ts> constexpr size_t cs(Ts... ns) { return (0 + ... + size_t{ns}); }
template <class... Extra, size_t named = cs(std::is_base_of<A, Extra>::value...),
          size_t self = cs(std::is_same<M, Extra>::value...)>
constexpr bool ex(size_t n, bool a, bool k) {
  return named == 0 || self + named + a + k == n;
}
template <class... E> int f(E...) {
  static_assert(ex<E...>(2, false, 0), "");
  return ex<E...>(3, true, false);
}
int main() { printf("%d%d%d\n", f(M(), A2()), f(), f(M())); }
