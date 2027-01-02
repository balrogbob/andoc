// <=> of the types of the library.
// std: c++20
// needs: concepts
#include <string>
#include <vector>
#include <optional>
#include <array>
#include <tuple>
#include <map>
#include <set>
#include <list>
#include <deque>
#include <variant>
#include <memory>
#include <chrono>
#include <string_view>
#include <compare>
#include <cstdio>
#include <system_error>
#include <typeindex>
#include <thread>
#include <functional>
#include <utility>
#include <algorithm>
struct S { std::string s; std::vector<int> v; std::optional<int> o; std::array<int,2> a; std::pair<int,std::string> p; std::tuple<int,double> t; auto operator<=>(const S&) const = default; };
template<class T> int c(const T& a, const T& b) { auto r = a <=> b; return r < 0 ? -1 : r > 0; }
template<class T> const char* k() { using R = decltype(std::declval<const T&>() <=> std::declval<const T&>()); return std::is_same_v<R, std::strong_ordering> ? "strong" : std::is_same_v<R, std::weak_ordering> ? "weak" : "partial"; }
struct L { int i; bool operator<(const L& o) const { return i < o.i; } bool operator==(const L&) const = default; };
template<class... T> requires(std::is_integral_v<T> && ...) int folded(T...) { return 1; }
template<class... T> int folded(T...) { return 2; }
template<class T, class U> concept Both = std::is_integral_v<T> && std::is_integral_v<U>;
template<class T, class U> requires(!std::is_same_v<T, U> && Both<T, U>) int commas(T, U) { return 1; }
template<class T, class U> requires(Both<T, U>) int commas(T, U) { return 2; }
template<class T> concept Ordered = requires(T a) { a <=> a; };
struct None {};
static_assert(!Ordered<std::vector<None>> && !Ordered<std::pair<int, None>> && !Ordered<std::optional<None>>);
static_assert(std::three_way_comparable<std::string, std::weak_ordering> && std::three_way_comparable<std::vector<std::string>>);
static_assert(std::cmp_less(-1, 1u) && !std::cmp_equal(-1, ~0u) && std::cmp_greater(~0u, -1) && std::cmp_not_equal(-1L, ~0ul));
static_assert(std::in_range<unsigned char>(255) && !std::in_range<unsigned char>(-1) && !std::in_range<int>(1ull << 40));
int main() {
  using namespace std::chrono_literals;
  S a{"a", {1}, 1, {1, 2}, {1, "x"}, {1, 2}}, b = a; b.t = {1, 3};
  printf("%d %d %d %s\n", c(a, b), c(b, a), c(a, a), k<S>());
  printf("%d %d\n", c(std::map<int,int>{{1,2}}, {{1,3}}), c(std::set<int>{1}, {1,3}));
  printf("%d %d\n", c(std::list<int>{1}, {1,3}), c(std::deque<int>{4}, {1,3}));
  printf("%d %s\n", c(std::variant<int,double>{1}, {2.}), k<std::variant<int,double>>());
  printf("%d %d\n", c(1s, 1s), c(std::string_view("a"), std::string_view("b")));
  auto p = std::make_unique<int>(1); auto q = std::make_shared<int>(1); printf("%d %d %d\n", (p <=> nullptr) > 0, c(q, q), c(p, p));
  printf("%d %s %s\n", c(std::vector<L>{{1}}, {{2}}), k<std::vector<L>>(), k<std::pair<L,int>>());
  printf("%d %d %d\n", std::optional<int>() <=> std::nullopt == 0, std::optional<int>(3) <=> 2 > 0, std::string("a") <=> "b" < 0);
  printf("%d\n", c(std::type_index(typeid(int)), std::type_index(typeid(int))));
  printf("%d\n", c(std::this_thread::get_id(), std::this_thread::get_id()));
  printf("%d %d\n", a.v.begin() <=> a.v.end() < 0, a.s.begin() <=> a.s.end() < 0);
  printf("%d\n", std::tuple<int,int>(1,2) <=> std::tuple<int,long>(1,3) < 0);
  int x[]{1,2}, y[]{1,3}; printf("%d\n", std::lexicographical_compare_three_way(x, x+2, y, y+2) < 0);
  printf("%d\n", std::compare_three_way()(1, 2) < 0);
  printf("%d%d %d\n", folded(1, 2L), folded(1, 2.0), commas(1, 2L));
  auto raw = std::make_unique_for_overwrite<int[]>(3); raw[2] = 5; printf("%d %d\n", raw[2], std::make_unique_for_overwrite<int>() != nullptr);
  std::string s = "abcdef"; s.insert(1, std::string_view("XYZ"), 1, 2); s.insert(0, std::string_view("pq"), 1); puts(s.c_str());
}
