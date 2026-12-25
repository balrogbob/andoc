#include <cstdio>
#include <type_traits>
#include <string>
#include <vector>
template <class, template <class...> class Op, class... A> struct det : std::false_type {};
template <template <class...> class Op, class... A>
struct det<std::void_t<Op<A...>>, Op, A...> : std::true_type {};
template <template <class...> class Op, class... A> inline constexpr bool is_det = det<void, Op, A...>::value;
template <class T>
using push_t = decltype(std::declval<T &>().push_back(std::declval<typename T::value_type>()));
template <class T> using c_str_t = decltype(std::declval<const T &>().c_str());
template <class T> using iter = typename T::iterator;
template <class T, std::enable_if_t<std::is_integral_v<T>, int> = 0> const char *k(T) { return "int"; }
template <class T, std::enable_if_t<std::is_floating_point<T>::value, int> = 0> const char *k(T) {
  return "fp";
}
template <class T> auto k(T t) -> decltype(t.size(), "sized") { return "sized"; }
const char *k(...) { return "other"; }
struct N {};
int main() {
  printf("%d%d%d%d%d\n", is_det<push_t, std::vector<int>>, is_det<push_t, int>, is_det<c_str_t, std::string>,
         is_det<c_str_t, std::vector<int>>, is_det<iter, std::string>);
  printf("%s %s %s %s\n", k(1), k(1.f), k(std::string()), k(N()));
}
