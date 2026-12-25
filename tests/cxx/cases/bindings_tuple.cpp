#include <tuple>
#include <map>
#include <string>
#include <cstdio>
struct My {
  int a, b;
};
namespace std {
template <> struct tuple_size<My> {
  static const int value = 2;
};
template <> struct tuple_element<0, My> {
  using type = int;
};
template <> struct tuple_element<1, My> {
  using type = const int;
};
} // namespace std
template <int I> int get(const My &m) { return I ? m.b : m.a; }
struct Me {
  int v = 3;
  template <int I> int &get() { return v; }
};
namespace std {
template <> struct tuple_size<Me> : integral_constant<int, 1> {};
template <size_t I> struct tuple_element<I, Me> {
  using type = int &;
};
} // namespace std
std::tuple<int, std::string> g(1, "x");
auto [ga, gb] = g;
auto &[gc, gd] = g;
int main() {
  std::tuple<int, std::string> t{1, "abc"};
  auto [a, b] = t;
  auto &[c, d] = t;
  c = 7;
  auto &&[e, f] = std::make_tuple(1, 2.5);
  static_assert(std::is_same_v<decltype(a), int>);
  static_assert(std::is_same_v<decltype(d), std::string>);
  std::map<std::string, int> m{{"k", 1}, {"l", 2}};
  for (auto &[k, v] : m) {
    v++;
    printf("%s %d\n", k.c_str(), v);
  }
  for (const auto &[k, v] : m)
    printf("%s %d\n", k.c_str(), v);
  auto [x, y] = My{4, 5};
  auto [z] = Me();
  z = 9;
  const auto [p, q] = t;
  auto [it, ok] = m.insert({"z", 5});
  gc = 8;
  auto l = [a = a, &b = b] { return a + b.size(); };
  printf("%d %s %d %s %d %g %d %d %d %d %d %d %d %zu\n", a, b.c_str(), std::get<0>(t), d.c_str(), e, f, x, y,
         z, p, ok, ga, std::get<0>(g), l());
}
