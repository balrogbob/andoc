// The views of <ranges>.
// std: c++20
// needs: concepts
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <forward_list>
#include <list>
#include <map>
#include <numeric>
#include <ranges>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace r = std::ranges;
namespace v = std::views;
using V = std::vector<int>;
template <class R> void show(const char *what, R &&c) {
  printf("%-10s", what);
  for (auto &&x : c) printf(" %d", int(x));
  puts("");
}
template <class T> constexpr int level() {
  if constexpr (r::contiguous_range<T>) return 5;
  else if constexpr (r::random_access_range<T>) return 4;
  else if constexpr (r::bidirectional_range<T>) return 3;
  else if constexpr (r::forward_range<T>) return 2;
  else if constexpr (r::input_range<T>) return 1;
  else return 0;
}
template <class R> void facts(const char *what, R &&) {
  using T = std::remove_cvref_t<R>;
  printf("%-10s %d %d%d%d%d%d\n", what, level<T>(), r::view<T>, r::sized_range<T>, r::common_range<T>,
         r::range<const T>, r::borrowed_range<T>);
}
static bool even(int x) { return x % 2 == 0; }
struct Point { int x, y; };

int main() {
  V a{1, 2, 3, 4, 5, 6, 7, 8};
  std::list<int> l(a.begin(), a.end());
  std::forward_list<int> f(a.begin(), a.end());
  std::map<int, std::string> m{{1, "one"}, {2, "two"}, {3, "three"}};

  show("filter", a | v::filter(even));
  show("transform", a | v::transform([](int x) { return x * x; }));
  show("chain", l | v::filter(even) | v::transform([](int x) { return x + 1; }) | v::take(3));
  show("reverse", v::reverse(a));
  show("rfilter", a | v::filter(even) | v::reverse);
  show("rr", a | v::reverse | v::reverse);
  show("take", f | v::take(3));
  show("take big", a | v::take(100));
  show("drop", l | v::drop(5));
  show("drop big", a | v::drop(100));
  show("while", a | v::take_while([](int x) { return x < 4; }));
  show("dropwhile", a | v::drop_while([](int x) { return x < 4; }));
  show("iota", v::iota(3, 8));
  show("iota inf", v::iota(3) | v::take(4));
  show("keys", m | v::keys);
  for (const std::string &s : m | v::values) printf("%s ", s.c_str());
  for (auto &s : m | v::values | v::reverse) printf("%s ", (s += "!").c_str());
  puts(m[2].c_str());
  std::vector<Point> pts{{1, 2}, {3, 4}};
  show("member", pts | v::transform(&Point::y));
  for (int &x : pts | v::transform(&Point::x)) x *= 10;
  printf("%d\n", pts[1].x);
  std::vector<V> nested{{1, 2}, {}, {3}, {}, {4, 5}, {}};
  show("join", nested | v::join);
  show("rjoin", nested | v::join | v::reverse);
  show("join val", v::iota(1, 4) | v::transform([](int n) { return V(n, n); }) | v::join);
  for (int &x : nested | v::join) x++;
  show("joined", nested[4]);
  std::string text = "a,bc,,def,";
  for (auto part : text | v::split(',')) printf("[%s]", std::string(part.begin(), part.end()).c_str());
  puts("");
  for (auto part : std::string_view("one--two--three") | v::split(std::string_view("--")))
    printf("[%.*s]", int(part.size()), part.data());
  puts("");
  for (auto part : std::string_view("xyz") | v::split(std::string_view(""))) printf("[%zu]", part.size());
  puts("");
  printf("%td %td\n", r::distance(std::string_view() | v::split(',')), r::distance(std::string_view(",") | v::split(',')));
  show("single", v::single(7));
  show("empty", v::empty<int>);
  show("counted", v::counted(l.begin(), 3));
  show("counted", v::counted(a.data() + 1, 2));
  auto common = f | v::take(4) | v::common;
  printf("%d\n", std::accumulate(common.begin(), common.end(), 0));
  std::istringstream in("4 5 6");
  show("istream", v::istream<int>(in));
  show("owned", V{9, 8, 7} | v::filter([](int x) { return x != 8; }));
  auto pipe = v::filter(even) | v::transform([](int x) { return -x; });
  show("pipe", a | pipe);
  show("pipe", l | pipe | v::drop(1));
  std::array<std::pair<int, char>, 2> pairs{{{1, 'a'}, {2, 'b'}}};
  show("elements", pairs | v::elements<1>);
  for (auto [i, c] : pairs) printf("%d%c ", i, c);
  puts("");
  V from(r::begin(common), r::end(common));
  auto tr = a | v::transform([](int x) { return x * 2; });
  V copy(tr.begin(), tr.end());
  show("vector", copy);
  printf("%d %d %zu %d %d\n", tr[2], tr.front(), tr.size(), tr.back(), *r::find(tr, 6));
  auto fl = a | v::filter(even);
  printf("%d %d %d %td\n", fl.front(), fl.back(), fl.empty(), r::distance(fl));
  printf("%d %d\n", bool(a | v::filter([](int x) { return x > 9; })), (a | v::take(0)).empty());
  auto squares = v::iota(1, 11) | v::transform([](int x) { return x * x; });
  printf("%d %d\n", r::max(squares), std::accumulate(squares.begin(), squares.end(), 0));
  printf("%d\n", int(r::lower_bound(squares, 50) - squares.begin()));
  auto up = text | v::transform([](char c) { return char(toupper(c)); });
  puts(std::string(up.begin(), up.end()).c_str());
  std::set<int> set;
  r::copy(a | v::filter(even), std::inserter(set, set.end()));
  printf("%zu\n", set.size());
  int captured = 3;
  show("capture", a | v::filter([&](int x) { return x > captured; }) | v::transform([captured](int x) { return x - captured; }));
  auto it = fl.begin();
  auto assign = a | v::filter([captured](int x) { return x > captured; });
  auto other = assign;
  other = assign;
  show("assigned", other);
  printf("%d\n", *++it);

  facts("filter", a | v::filter(even));
  facts("filter l", f | v::filter(even));
  facts("transform", tr);
  facts("transf l", l | v::transform(even));
  facts("take", a | v::take(2));
  facts("take l", l | v::take(2));
  facts("take f", f | v::take(2));
  facts("drop", a | v::drop(2));
  facts("drop l", l | v::drop(2));
  facts("while", a | v::take_while(even));
  facts("dropwhile", a | v::drop_while(even));
  facts("reverse", a | v::reverse);
  facts("iota", v::iota(1, 2));
  facts("iota inf", v::iota(1));
  facts("keys", m | v::keys);
  facts("elements", pairs | v::elements<0>);
  facts("join", nested | v::join);
  facts("split", text | v::split(','));
  facts("common", common);
  facts("single", v::single(1));
  facts("empty", v::empty<int>);
  facts("istream", v::istream<int>(in));
  facts("owned", v::all(V{1}));
  facts("ref", v::all(a));
  static_assert(std::is_same_v<decltype(std::string_view("abc") | v::take(2)), std::string_view>);
  static_assert(std::is_same_v<decltype(v::iota(1, 5) | v::drop(2)), r::iota_view<int, int>>);
  static_assert([] {
    int sum = 0;
    for (int x : v::iota(0, 10) | v::filter([](int x) { return x % 3 == 0; }) | v::transform([](int x) { return x * 2; }))
      sum += x;
    return sum;
  }() == 36);
  static_assert(std::random_access_iterator<decltype(tr.begin())> && std::sized_sentinel_for<decltype(tr.end()), decltype(tr.begin())>);
}
