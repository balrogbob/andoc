// <iterator>.
#include <array>
#include <initializer_list>
#include <iterator>
#include <type_traits>
#include <test.h>

struct Sink {
  using value_type = int;
  using iterator = int*;
  int v[16];
  int n = 0;
  void push_back(int x) { v[n++] = x; }
  void push_front(int x) {
    for (int i = n++; i > 0; i--)
      v[i] = v[i - 1];
    v[0] = x;
  }
  int* insert(int* at, int x) {
    for (int* i = v + n++; i > at; i--)
      *i = i[-1];
    *at = x;
    return at;
  }
};

int main() {
  int a[5] = {1, 2, 3, 4, 5};
  CHECK(std::distance(a, a + 5) == 5 && *std::next(a) == 2 && *std::prev(a + 5) == 5);
  InputIt in{a};
  std::advance(in, 3);
  CHECK(*in == 4);
  BidirIt bi{a + 4};
  std::advance(bi, -2);
  CHECK(*bi == 3 && std::distance(ForwardIt{a}, ForwardIt{a + 4}) == 4);
  CHECK(*std::next(bi, -1) == 2);

  static_assert(std::is_same_v<std::iterator_traits<const int*>::value_type, int>);
  static_assert(std::is_same_v<std::iterator_traits<int*>::iterator_category,
                               std::random_access_iterator_tag>);
  static_assert(std::is_same_v<std::reverse_iterator<BidirIt>::iterator_category,
                               std::bidirectional_iterator_tag>);

  for (auto i = std::rbegin(a); i != std::rend(a); ++i)
    std::printf("%d", *i);
  auto r = std::make_reverse_iterator(a + 5);
  CHECK(r[1] == 4 && *(r + 2) == 3 && std::rend(a) - r == 5 && r < std::rend(a));
  std::reverse_iterator<const int*> cr = r;
  CHECK(cr == r && cr.base() == a + 5);

  Sink s;
  auto back = std::back_inserter(s);
  *back++ = 1;
  back = 2;
  *std::front_inserter(s) = 0;
  auto ins = std::inserter(s, s.v + 1);
  ins = 7;
  ins = 8;
  std::printf(" ");
  for (int i = 0; i < s.n; i++)
    std::printf("%d", s.v[i]);

  MoveOnly m[2] = {MoveOnly(1), MoveOnly(2)};
  auto mi = std::make_move_iterator(m);
  MoveOnly taken = *mi;
  CHECK(taken.v == 1 && m[0].v == -1 && std::make_move_iterator(m + 2) - mi == 2);

  std::initializer_list<int> il{4, 5, 6};
  CHECK(std::size(il) == 3 && std::size(a) == 5 && !std::empty(a) && *std::data(il) == 4);
  CHECK(*std::begin(il) == 4 && *std::rbegin(il) == 6);
  std::array<int, 3> arr{7, 8, 9};
  CHECK(std::cbegin(arr) + 3 == std::cend(arr) && *std::crbegin(arr) == 9);
  std::printf(" ok\n");
}
