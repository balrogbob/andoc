// <algorithm>.
#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>
#include <utility>
#include <test.h>

static unsigned rnd() {
  static unsigned s = 1;
  s = s * 1103515245 + 12345;
  return s >> 8;
}
struct Item {
  int key, seq;
};
static void print(const int* a, int n) {
  for (int i = 0; i < n; i++)
    std::printf("%d ", a[i]);
  std::printf("\n");
}

static void sorting() {
  static int a[5000], b[5000];
  for (int n : {0, 1, 2, 15, 16, 17, 100, 1000, 5000}) {
    for (int mode = 0; mode < 5; mode++) {
      for (int i = 0; i < n; i++)
        a[i] = mode == 0 ? rnd() % 1000 : mode == 1 ? i : mode == 2 ? n - i
               : mode == 3 ? 7 : i % 16;
      std::copy(a, a + n, b);
      std::sort(a, a + n);
      CHECK(std::is_sorted(a, a + n));
      std::make_heap(b, b + n);
      CHECK(std::is_heap(b, b + n));
      std::sort_heap(b, b + n);
      CHECK(std::equal(a, a + n, b));
      std::shuffle(b, b + n, [] {
        struct G {
          using result_type = unsigned;
          static constexpr unsigned min() { return 0; }
          static constexpr unsigned max() { return 0xffffff; }
          unsigned operator()() { return rnd() & 0xffffff; }
        };
        return G();
      }());
      CHECK(std::is_permutation(b, b + (n < 200 ? n : 0), a));
      if (n) {
        std::nth_element(b, b + n / 3, b + n);
        CHECK(b[n / 3] == a[n / 3]);
        CHECK(n / 3 == 0 || *std::max_element(b, b + n / 3) <= b[n / 3]);
        std::partial_sort(b, b + n / 2, b + n);
        CHECK(std::equal(b, b + n / 2, a));
      }
      std::sort(b, b + n, std::greater<>());
      CHECK(std::is_sorted(b, b + n, std::greater<>()));
    }
  }
  for (int n : {10, 100, 3000}) {
    static Item it[3000];
    for (int i = 0; i < n; i++)
      it[i] = {int(rnd() % 8), i};
    auto by_key = [](const Item& x, const Item& y) { return x.key < y.key; };
    std::stable_sort(it, it + n, by_key);
    for (int i = 1; i < n; i++)
      CHECK(it[i - 1].key < it[i].key || (it[i - 1].key == it[i].key && it[i - 1].seq < it[i].seq));
    std::rotate(it, it + n / 3, it + n);
    Item* mid = std::is_sorted_until(it, it + n, by_key);
    std::inplace_merge(it, mid, it + n, by_key);
    CHECK(std::is_sorted(it, it + n, by_key));
  }
  std::unique_ptr<int> p[40];
  for (int i = 0; i < 40; i++)
    p[i] = std::make_unique<int>((i * 17) % 40);
  auto less = [](auto& x, auto& y) { return *x < *y; };
  std::stable_sort(p, p + 40, less);
  CHECK(*p[0] == 0 && *p[39] == 39);
  std::sort(p, p + 40, [&](auto& x, auto& y) { return less(y, x); });
  CHECK(*p[0] == 39);
}

int main() {
  sorting();
  int a[10] = {3, 1, 4, 1, 5, 9, 2, 6, 5, 3};
  int b[20];
  CHECK(std::count(a, a + 10, 5) == 2 && std::count_if(a, a + 10, [](int x) { return x > 4; }) == 4);
  CHECK(std::find(a, a + 10, 9) == a + 5 && std::find_if_not(a, a + 10, [](int x) { return x < 4; }) == a + 2);
  CHECK(std::all_of(a, a + 10, [](int x) { return x > 0; }) && std::any_of(a, a + 10, [](int x) { return x == 9; }) && std::none_of(a, a + 10, [](int x) { return x == 7; }));
  int pat[2] = {1, 5};
  CHECK(std::search(a, a + 10, pat, pat + 2) == a + 3 && std::find_end(a, a + 10, a + 1, a + 2) == a + 3);
  CHECK(std::find_first_of(a, a + 10, pat + 1, pat + 2) == a + 4);
  CHECK(std::adjacent_find(a, a + 10) == a + 10 && std::search_n(a, a + 10, 1, 9) == a + 5);
  CHECK(std::mismatch(a, a + 10, a).first == a + 10);
  int sum = 0;
  std::for_each(a, a + 10, [&](int x) { sum += x; });
  CHECK(sum == 39);
  auto mm = std::minmax_element(a, a + 10);
  CHECK(mm.first == a + 1 && mm.second == a + 5 && std::min_element(a, a + 10) == a + 1);
  CHECK(std::min(2, 1) == 1 && std::max({1, 5, 3}) == 5 && std::minmax({4, 2, 8}).second == 8);
  CHECK(std::minmax(3, 1).first == 1 && std::clamp(10, 0, 5) == 5);
  CHECK(std::lexicographical_compare(a, a + 2, a, a + 3));

  int n = std::copy_if(a, a + 10, b, [](int x) { return x % 2; }) - b;
  print(b, n);
  std::transform(a, a + 10, b, [](int x) { return x * 2; });
  print(b, 10);
  std::replace(b, b + 10, 2, -2);
  std::replace_if(b, b + 10, [](int x) { return x > 10; }, 0);
  print(b, 10);
  print(b, std::remove(b, b + 10, 0) - b);
  std::sort(b, b + 6);
  print(b, std::unique(b, b + 6) - b);
  std::reverse(b, b + 6);
  print(b, 6);
  std::rotate_copy(b, b + 2, b + 6, b + 10);
  print(b + 10, 6);
  std::fill(b, b + 4, 1);
  std::generate_n(b + 4, 4, [i = 0]() mutable { return i++; });
  print(b, 8);
  print(b, std::partition(b, b + 8, [](int x) { return x == 1; }) - b);
  int c[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  std::stable_partition(c, c + 8, [](int x) { return x % 3 == 0; });
  print(c, 8);
  CHECK(std::is_partitioned(c, c + 8, [](int x) { return x % 3 == 0; }));

  int x[5] = {1, 2, 2, 4, 6}, y[4] = {2, 3, 6, 7};
  CHECK(std::lower_bound(x, x + 5, 2) == x + 1 && std::upper_bound(x, x + 5, 2) == x + 3);
  CHECK(std::equal_range(x, x + 5, 2).second - x == 3 && std::binary_search(x, x + 5, 4));
  CHECK(!std::binary_search(x, x + 5, 3) && std::includes(x, x + 5, x + 1, x + 3));
  CHECK(std::lower_bound(ForwardIt{x}, ForwardIt{x + 5}, 4).p == x + 3);
  print(b, std::merge(x, x + 5, y, y + 4, b) - b);
  print(b, std::set_union(x, x + 5, y, y + 4, b) - b);
  print(b, std::set_intersection(x, x + 5, y, y + 4, b) - b);
  print(b, std::set_difference(x, x + 5, y, y + 4, b) - b);
  print(b, std::set_symmetric_difference(x, x + 5, y, y + 4, b) - b);
  print(b, std::partial_sort_copy(a, a + 10, b, b + 4) - b);

  int perm[3] = {1, 2, 3};
  do
    print(perm, 3);
  while (std::next_permutation(perm, perm + 3));
  std::prev_permutation(perm, perm + 3);
  print(perm, 3);
  int heap[8] = {0};
  for (int i = 0; i < 8; i++) {
    heap[i] = a[i];
    std::push_heap(heap, heap + i + 1);
  }
  for (int i = 8; i > 0; i--) {
    std::printf("%d", heap[0]);
    std::pop_heap(heap, heap + i);
  }
  std::printf("\n");

  MoveOnly m[4] = {4, 3, 2, 1};
  std::sort(m, m + 4);
  std::rotate(ForwardIt{a}, ForwardIt{a + 3}, ForwardIt{a + 10});
  print(a, 10);
  std::reverse(BidirIt{a}, BidirIt{a + 10});
  print(a, 10);
  int smp[4];
  struct Zero {
    using result_type = unsigned;
    static constexpr unsigned min() { return 0; }
    static constexpr unsigned max() { return ~0u; }
    unsigned s = 7;
    unsigned operator()() { return s = s * 1664525 + 1013904223; }
  } g;
  CHECK(std::sample(a, a + 10, smp, 4, g) == smp + 4);
  CHECK(std::sample(a, a + 2, smp, 4, g) == smp + 2);
  CHECK(m[0].v == 1 && m[3].v == 4);
  std::printf("algorithm ok\n");
}
