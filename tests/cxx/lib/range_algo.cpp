// The algorithms of std::ranges.
// std: c++20
// needs: concepts
#include <algorithm>
#include <array>
#include <cstdio>
#include <forward_list>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace r = std::ranges;
using V = std::vector<int>;
struct Item {
  std::string name;
  int n;
  int twice() const { return 2 * n; }
  bool operator==(const Item &) const = default;
};
template <class R> void show(const char *what, R &&c) {
  printf("%-10s", what);
  for (auto &&x : c) {
    if constexpr (requires { x.name; }) printf(" %s%d", x.name.c_str(), x.n);
    else printf(" %d", int(x));
  }
  puts("");
}
// The zero at its end is what stops it.
struct Zero {
  friend bool operator==(const int *p, Zero) { return *p == 0; }
};
static bool odd(int x) { return x & 1; }
struct Calls {
  int *n;
  bool operator()(int a, int b) { return ++*n, a < b; }
};

static void queries() {
  V v{4, 8, 15, 16, 23, 42, 8};
  std::list<int> l(v.begin(), v.end());
  std::forward_list<int> f(v.begin(), v.end());
  std::vector<Item> it{{"b", 3}, {"a", 1}, {"c", 2}};
  const int z[] = {5, 6, 7, 0};
  printf("%d %d %d\n", r::all_of(v, odd), r::any_of(l, odd), r::none_of(f.begin(), f.end(), odd));
  printf("%d %d\n", r::all_of(it, odd, &Item::n), r::any_of(it, [](int x) { return x == 6; }, &Item::twice));
  printf("%td %td %td\n", r::find(v, 15) - v.begin(), r::distance(l.begin(), r::find(l, 23)), r::find(v, 1) - v.begin());
  printf("%s %td\n", r::find(it, 1, &Item::n)->name.c_str(), r::find(z, Zero(), 7) - z);
  printf("%td %td\n", r::find_if(v, odd) - v.begin(), r::find_if_not(it, odd, &Item::n) - it.begin());
  printf("%td %td %td\n", r::count(v, 8), r::count_if(it, odd, &Item::n), r::count(z, Zero(), 6));
  printf("%td %td\n", r::adjacent_find(v) - v.begin(), r::adjacent_find(v, r::greater()) - v.begin());
  static_assert(std::is_same_v<decltype(r::find(V(), 1)), r::dangling>);
  static_assert(std::is_same_v<decltype(r::find(std::string_view(), 'a')), std::string_view::iterator>);
  auto m = r::mismatch(v, std::array{4, 8, 16});
  printf("%td %d\n", m.in1 - v.begin(), *m.in1);
  printf("%d %d %d\n", r::equal(v, l), r::equal(v, V{1}), r::equal(it, V{6, 2, 4}, {}, &Item::twice));
  printf("%d %d\n", r::lexicographical_compare(V{1, 2}, V{1, 3}), r::lexicographical_compare(v, l));
  auto s = r::search(v, V{16, 23});
  printf("%td %zu %d\n", s.begin() - v.begin(), s.size(), r::search(l, V{1}).empty());
  V twos{1, 2, 2, 5, 2, 2, 2, 3};
  printf("%td %d\n", r::search_n(twos, 3, 2).begin() - twos.begin(), r::search_n(twos, 4, 2).empty());
  V e{1, 2, 3, 1, 2, 4};
  printf("%td %td\n", r::find_end(e, V{1, 2}).begin() - e.begin(), r::find_first_of(e, V{4, 3}) - e.begin());
  printf("%d %d\n", r::is_permutation(e, V{4, 3, 2, 1, 2, 1}), r::is_permutation(e, V{4, 3, 2, 1, 2, 2}));
  int sum = 0;
  auto fe = r::for_each(it, [&sum](int x) { sum += x; }, &Item::n);
  r::for_each_n(v.begin(), 2, [&sum](int x) { sum += x; });
  printf("%d %d\n", sum, fe.in == it.end());
  printf("%td\n", r::distance(z, Zero()));
}

static void changes() {
  V v{1, 2, 3, 4, 5, 6}, o;
  r::copy(v, std::back_inserter(o));
  r::copy_n(v.begin(), 2, std::back_inserter(o));
  auto ci = r::copy_if(v, std::back_inserter(o), odd);
  show("copy", o);
  printf("%d\n", ci.in == v.end());
  int a[8] = {};
  auto cp = r::copy(v, a + 1);
  printf("%td %d\n", cp.out - a, cp.in == v.end());
  r::copy_backward(v.begin(), v.begin() + 3, a + 8);
  show("backward", a);
  std::vector<std::unique_ptr<int>> u, w(2);
  u.push_back(std::make_unique<int>(5));
  u.push_back(std::make_unique<int>(6));
  r::move(u, w.begin());
  printf("%d %d %d\n", *w[0], *w[1], !u[0]);
  r::move_backward(w, u.end());
  printf("%d %d\n", *u[1], !w[1]);
  V f(5);
  r::fill(f, 7);
  r::fill_n(f.begin(), 2, 1);
  show("fill", f);
  std::list<char> lc(3);
  r::fill(lc, 65);
  show("fill", lc);
  int n = 0;
  r::generate(f, [&] { return n++; });
  r::generate_n(f.begin(), 2, [&] { return n * 10; });
  show("generate", f);
  o.clear();
  r::transform(v, std::back_inserter(o), [](int x) { return x * x; });
  r::transform(v, f, std::back_inserter(o), std::plus<>());
  std::vector<Item> it{{"b", 3}, {"a", 1}, {"c", 2}};
  r::transform(it, std::back_inserter(o), std::negate<>(), &Item::n);
  r::transform(it, std::back_inserter(o), &Item::twice);
  show("transform", o);
  r::replace(o, 4, -4);
  r::replace_if(o, [](int x) { return x < 0; }, 0);
  r::replace_if(it, [](int x) { return x == 1; }, Item{"z", 9}, &Item::n);
  show("replace", o);
  show("replace", it);
  V c;
  r::replace_copy(v, std::back_inserter(c), 1, 100);
  r::replace_copy_if(v, std::back_inserter(c), odd, 0);
  r::remove_copy(v, std::back_inserter(c), 1);
  r::remove_copy_if(v, std::back_inserter(c), odd);
  r::reverse_copy(v, std::back_inserter(c));
  r::rotate_copy(v, v.begin() + 2, std::back_inserter(c));
  r::unique_copy(V{1, 1, 2, 2, 1}, std::back_inserter(c));
  show("copies", c);
  auto gone = r::remove(c, 2);
  c.erase(gone.begin(), gone.end());
  auto g2 = r::remove_if(c, odd);
  printf("%zu\n", g2.size());
  c.erase(g2.begin(), g2.end());
  show("remove", c);
  auto un = r::unique(c, r::equal_to(), [](int x) { return x / 4; });
  c.erase(un.begin(), un.end());
  show("unique", c);
  r::swap_ranges(v, a);
  show("swap", v);
  r::reverse(v);
  show("reverse", v);
  std::list<int> l{1, 2, 3, 4, 5};
  r::reverse(l);
  auto rot = r::rotate(l, std::next(l.begin()));
  printf("%d\n", *rot.begin());
  show("rotate", l);
  std::mt19937 gen(1);
  V q = v, p;
  r::shuffle(q, gen);
  printf("%d\n", r::is_permutation(q, v));
  r::sample(v, std::back_inserter(p), 3, gen);
  printf("%zu\n", p.size());
}

static void sorting() {
  V v{5, 3, 9, 1, 7, 3, 8, 2};
  std::vector<Item> it{{"b", 3}, {"a", 1}, {"c", 2}, {"d", 1}, {"e", 3}};
  r::sort(v);
  show("sort", v);
  r::sort(v, r::greater());
  show("greater", v);
  r::sort(v.begin(), v.end(), {}, [](int x) { return x % 5; });
  printf("%d\n", r::is_sorted(v, {}, [](int x) { return x % 5; }));
  auto st = it;
  r::stable_sort(st, {}, &Item::n);
  show("stable", st);
  r::sort(it, r::greater{}, &Item::name);
  show("proj", it);
  int calls = 0;
  V big(200);
  r::generate(big, [k = 7]() mutable { return k = k * 31 % 1009; });
  r::sort(big, Calls{&calls});
  printf("%d %d\n", r::is_sorted(big), calls > 200);
  r::partial_sort(v, v.begin() + 3);
  printf("%d %d %d\n", v[0], v[1], v[2]);
  r::nth_element(v, v.begin() + 4);
  printf("%d\n", v[4]);
  V top(3);
  r::partial_sort_copy(V{9, 2, 7, 4}, top, r::greater());
  show("top", top);
  V h{3, 1, 4, 1, 5, 9};
  r::make_heap(h);
  printf("%d %d\n", r::is_heap(h), h[0]);
  r::pop_heap(h);
  h.pop_back();
  h.push_back(7);
  r::push_heap(h);
  printf("%d %td\n", h[0], r::is_heap_until(h) - h.begin());
  r::sort_heap(h);
  show("heap", h);
  V up{1, 2, 1};
  printf("%td %td\n", r::is_sorted_until(up) - up.begin(), r::is_sorted_until(h) - h.begin());

  V s{1, 2, 2, 4, 7};
  printf("%td %td %zu %d %d\n", r::lower_bound(s, 2) - s.begin(), r::upper_bound(s, 2) - s.begin(),
         r::equal_range(s, 2).size(), r::binary_search(s, 4), r::binary_search(s, 5));
  printf("%s\n", r::lower_bound(st, 2, {}, &Item::n)->name.c_str());
  printf("%td\n", r::partition_point(s, [](int x) { return x < 4; }) - s.begin());
  V t{2, 3, 7, 9}, o;
  r::merge(s, t, std::back_inserter(o));
  show("merge", o);
  o.clear();
  r::set_union(s, t, std::back_inserter(o));
  show("union", o);
  o.clear();
  r::set_intersection(s, t, std::back_inserter(o));
  show("both", o);
  o.clear();
  r::set_difference(s, t, std::back_inserter(o));
  show("minus", o);
  o.clear();
  r::set_symmetric_difference(s, t, std::back_inserter(o));
  show("either", o);
  printf("%d %d\n", r::includes(s, V{2, 7}), r::includes(s, t));
  V im{1, 5, 9, 2, 3, 10};
  r::inplace_merge(im, im.begin() + 3);
  show("inplace", im);

  V p{1, 2, 3, 4, 5, 6, 7};
  auto hi = r::stable_partition(p, odd);
  show("parts", p);
  printf("%zu %d\n", hi.size(), r::is_partitioned(p, odd));
  auto h2 = r::partition(p, [](int x) { return x > 4; });
  printf("%zu %d\n", h2.size(), r::all_of(h2, [](int x) { return x <= 4; }));
  V y, n;
  r::partition_copy(V{1, 2, 3, 4}, std::back_inserter(y), std::back_inserter(n), odd);
  show("yes", y);
  show("no", n);
  V perm{1, 2, 3};
  do
    printf("%d%d%d ", perm[0], perm[1], perm[2]);
  while (r::next_permutation(perm).found);
  printf("%d\n", r::prev_permutation(perm).found);
}

static void least() {
  V v{4, 8, 1, 8, 1};
  std::vector<Item> it{{"b", 3}, {"a", 1}, {"c", 2}};
  printf("%td %td\n", r::min_element(v) - v.begin(), r::max_element(v) - v.begin());
  auto mm = r::minmax_element(v);
  printf("%td %td\n", mm.min - v.begin(), mm.max - v.begin());
  auto [lo, hi] = r::minmax(v);
  printf("%d %d %d %d %d\n", r::min(v), r::max(v), lo, hi, r::max({3, 9, 2}));
  printf("%s %s\n", r::max(it, {}, &Item::n).name.c_str(), r::min_element(it, {}, &Item::name)->name.c_str());
  printf("%d %d %d\n", r::min(3, 2), r::max(3, 2, r::greater()), r::clamp(11, 0, 9));
  std::istringstream in("5 7 6");
  std::istream_iterator<int> from(in);
  printf("%d\n", r::count_if(from, std::istream_iterator<int>(), odd) == 2);
}

int main() {
  queries();
  changes();
  sorting();
  least();
  static_assert(r::max(std::array{1, 5, 2}) == 5 && r::equal(std::array{1, 2}, std::array{1, 2}));
  constexpr auto sorted = [] {
    std::array a{3, 1, 2};
    r::sort(a);
    return a;
  }();
  static_assert(sorted[0] == 1 && sorted[2] == 3);

  // Steps
  std::list<int> l{1, 2, 3, 4};
  auto i = l.begin();
  auto left = r::advance(i, 6, l.end());
  printf("%td %d\n", left, i == l.end());
  printf("%d %d %d\n", *r::next(l.begin()), *r::prev(l.end(), 2), r::next(l.begin(), l.end()) == l.end());
  std::counted_iterator c(l.begin(), 3);
  V from;
  r::copy(c, std::default_sentinel, std::back_inserter(from));
  show("counted", from);
  using Common = std::common_iterator<std::counted_iterator<std::list<int>::iterator>, std::default_sentinel_t>;
  Common first(c), last(std::default_sentinel);
  V by(first, last);
  show("common", by);

  // On raw memory
  alignas(std::string) char raw[3 * sizeof(std::string)];
  auto *s = reinterpret_cast<std::string *>(raw);
  std::vector<std::string> src{"one", "two", std::string(30, 'x')};
  auto u = r::uninitialized_copy(src, r::subrange(s, s + 3));
  printf("%s %s %td\n", s[1].c_str(), s[2].c_str(), u.out - s);
  r::destroy(s, s + 3);
  r::uninitialized_fill(s, s + 2, "fill");
  printf("%s\n", s[1].c_str());
  r::destroy_n(s, 2);
  r::uninitialized_default_construct(s, s + 2);
  printf("%zu\n", s[1].size());
  r::destroy_at(s);
  r::construct_at(s, 3, 'y');
  printf("%s\n", s[0].c_str());
  r::destroy(s, s + 2);
  r::uninitialized_move(src, r::subrange(s, s + 3));
  printf("%s %d\n", s[0].c_str(), src[2].empty());
  r::destroy(s, s + 3);

  static_assert(std::sortable<V::iterator> && !std::sortable<V::const_iterator> && std::sortable<std::list<int>::iterator>);
  static_assert(std::permutable<std::list<int>::iterator> && std::mergeable<int *, const int *, int *>);
  static_assert(std::indirect_unary_predicate<bool (*)(int), int *> && !std::indirect_unary_predicate<bool (*)(int), std::string *>);
  static_assert(std::is_same_v<std::projected<Item *, int Item::*>::value_type, int>);
  static_assert(std::is_same_v<std::indirect_result_t<std::negate<> &, short *>, int>);
}
