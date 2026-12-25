// flags: -std=c++20
#include <type_traits>
template <class T, class U>
concept df = !__is_same(T, U);
namespace D {
template <class T, class U>
concept same = __is_same(T, U);
}
template <class R> struct rv {
  R *r;
  static void sf(R &);
  static void sf(R &&) = delete;
  template <df<rv> T>
    requires requires { sf(static_cast<T>(*(std::remove_reference_t<T> *)0)); }
  constexpr rv(T &&t) : r(&t) {}
};
template <class R> rv(R &) -> rv<R>;
template <class T>
concept can = requires { rv(*(std::remove_reference_t<T> *)0); };
int main() {
  int i = 3;
  rv v(i);
  static_assert(D::same<decltype(v), rv<int>> && can<int &>);
  return *v.r - 3;
}
