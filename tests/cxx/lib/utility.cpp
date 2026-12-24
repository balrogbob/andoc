// <utility>, <tuple> and <array>.
#include <array>
#include <exception>
#include <tuple>
#include <utility>
#include <test.h>

struct Explicit { int v; explicit Explicit(int v) : v(v) {} };
struct Empty {};

static constexpr std::pair<int, char> cp{1, 'a'};
static_assert(cp.first == 1 && cp.second == 'a');
static_assert(std::is_trivially_copyable_v<std::pair<int, int>>
              || !std::is_trivially_copy_assignable_v<std::pair<int, int>>);
static_assert(std::is_convertible_v<std::pair<int, int>, std::pair<long, long>>);
static_assert(!std::is_convertible_v<std::pair<int, int>, std::pair<Explicit, int>>);
static_assert(!std::is_default_constructible_v<std::pair<Explicit, int>>);
static constexpr std::tuple<int, char, Empty> ct{1, 'b', Empty()};
static_assert(std::get<0>(ct) == 1 && std::get<char>(ct) == 'b' && sizeof(ct) == 8);
static_assert(std::tuple_size_v<decltype(ct)> == 3);
static_assert(std::is_same_v<std::tuple_element_t<1, decltype(ct)>, const char>);
static_assert(!std::is_convertible_v<std::tuple<int>, std::tuple<Explicit>>);
static_assert(std::is_constructible_v<std::tuple<Explicit>, int>);
static constexpr std::array<int, 3> ca{3, 1, 2};
static_assert(ca.size() == 3 && ca[1] == 1 && std::get<2>(ca) == 2);

static int sum3(int a, int b, int c) { return a + b + c; }
struct Three { int a, b, c; Three(int a, int b, int c) : a(a), b(b), c(c) {} };

int main() {
  auto p = std::make_pair(1, Counted(2));
  std::pair<long, Counted> q = p;
  CHECK(q.first == 1 && q.second.v == 2 && p.second.v == 2);
  std::pair<long, Counted> r = std::move(p);
  CHECK(r.second.v == 2 && p.second.v == -1);
  int x = 0, y = 0;
  std::pair<int&, int&> refs(x, y);
  refs = std::make_pair(3, 4);
  CHECK(x == 3 && y == 4);
  std::pair<std::pair<int, int>, int> nested{{1, 2}, 3};
  CHECK(nested.first.second == 2);
  std::pair<Counted, std::pair<int, int>> pw(std::piecewise_construct,
                                             std::forward_as_tuple(7),
                                             std::forward_as_tuple(8, 9));
  CHECK(pw.first.v == 7 && pw.second.second == 9);
  CHECK(std::make_pair(1, 2) < std::make_pair(1, 3) && std::make_pair(2, 0) > std::make_pair(1, 9));
  std::swap(x, y);
  CHECK(x == 4 && std::exchange(x, 10) == 4 && x == 10);
  CHECK(std::get<int>(std::make_pair(1.5, 2)) == 2);
  MoveOnly m(5);
  MoveOnly n = std::move(m);
  CHECK(n.v == 5 && m.v == -1);
  static_assert(std::is_same_v<decltype(std::move_if_noexcept(n)), MoveOnly&&>);
  static_assert(std::is_same_v<decltype(std::as_const(x)), const int&>);
  static_assert(std::is_same_v<std::make_index_sequence<3>, std::index_sequence<0, 1, 2>>);

  int a;
  char b;
  std::tie(a, b) = std::make_tuple(5, 'c');
  CHECK(a == 5 && b == 'c');
  std::tie(a, std::ignore) = std::make_pair(6, 7);
  CHECK(a == 6);
  auto cat = std::tuple_cat(ct, std::make_tuple(2.5), std::tuple<>(), std::make_pair(1, 2));
  static_assert(std::tuple_size_v<decltype(cat)> == 6);
  CHECK(std::get<3>(cat) == 2.5 && std::get<5>(cat) == 2);
  auto [i, c, empty] = ct;
  (void)empty;
  CHECK(i == 1 && c == 'b');
  auto [k, v] = std::make_pair(1, 2);
  CHECK(k + v == 3);
  auto& [a0, a1, a2] = ca;
  CHECK(a0 + a1 + a2 == 6);
  std::tuple<long, long> l = std::make_tuple(1, 2);
  std::tuple<Counted, int> t1(Counted(1), 2), t2(t1);
  t2 = std::make_tuple(3, 4);
  std::swap(t1, t2);
  CHECK(std::get<0>(t1).v == 3 && std::get<0>(t2).v == 1);
  CHECK(l == std::make_tuple(1, 2) && l < std::make_tuple(1, 3) && l != std::make_tuple(2, 2));
  std::tuple<int> one(1), copy(one);
  std::tuple<std::tuple<int>> wrapped(one);
  CHECK(std::get<0>(std::get<0>(wrapped)) == std::get<0>(copy));
  std::tuple<MoveOnly> mo(MoveOnly(9));
  auto mo2 = std::move(mo);
  CHECK(std::get<0>(mo2).v == 9 && std::get<0>(mo).v == -1);
  CHECK(std::apply(sum3, std::make_tuple(1, 2, 3)) == 6);
  CHECK(std::apply(sum3, std::array<int, 3>{1, 2, 3}) == 6);
  Three th = std::make_from_tuple<Three>(std::make_tuple(1, 2, 3));
  CHECK(th.c == 3);

  std::array<int, 3> ar{1, 2, 3};
  std::array<int, 3> br{1, 2, 4};
  CHECK(ar < br && ar != br && ar.front() == 1 && ar.back() == 3 && *ar.rbegin() == 3);
  CHECK_THROWS(ar.at(3), std::exception);
  ar.swap(br);
  CHECK(ar[2] == 4);
  ar.fill(7);
  CHECK(ar[0] == 7 && ar[2] == 7);
  std::array<Explicit, 0> none{};
  CHECK(none.empty() && none.begin() == none.end());
  std::array deduced{1, 2, 3, 4};
  static_assert(std::is_same_v<decltype(deduced), std::array<int, 4>>);
  CHECK(Counted::live >= 0);
  std::printf("utility ok\n");
}
