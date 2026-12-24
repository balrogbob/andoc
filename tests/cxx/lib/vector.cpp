// <vector>.
// std: c++20
#include <initializer_list>
#include <string>
#include <stdexcept>
#include <utility>
#include <vector>
#include <test.h>

struct ThrowingMove {
  int v;
  ThrowingMove(int v) : v(v) {}
  ThrowingMove(const ThrowingMove& o) : v(o.v) { Counted::burn(); }
  ThrowingMove(ThrowingMove&& o) noexcept(false) : v(o.v) { o.v = -1; }
  ThrowingMove& operator=(const ThrowingMove&) = default;
};

static int value(int x) { return x; }
static int value(const Counted& x) { return x.v; }
template<class V> static unsigned long long digest(const V& v) {
  unsigned long long h = v.size();
  for (auto&& x : v)
    h = h * 131 + value(x);
  return h;
}
static unsigned rnd() {
  static unsigned s = 3;
  s = s * 1103515245 + 12345;
  return s >> 8;
}

template<class T> static void fuzz() {
  std::vector<T> v;
  unsigned long long h = 0;
  for (int step = 0; step < 3000; step++) {
    std::size_t n = v.size(), pos = n ? rnd() % (n + 1) : 0, len = rnd() % 8;
    int x = rnd() % 2;
    T list[3] = {T(x), T(1 - x), T(x)};
    switch (rnd() % 12) {
    case 0: v.insert(v.begin() + pos, T(x)); break;
    case 1: v.insert(v.begin() + pos, len, T(x)); break;
    case 2: v.insert(v.begin() + pos, list, list + 3); break;
    case 3: if (pos < n) v.erase(v.begin() + pos); break;
    case 4: v.erase(v.begin() + pos, v.begin() + pos + (n - pos) / 2); break;
    case 5: v.push_back(T(x)); break;
    case 6: if (n) v.pop_back(); break;
    case 7: v.resize(n / 2 + len, T(x)); break;
    case 8: v.assign(len * 3, T(x)); break;
    case 9: if (n) v.push_back(v[pos % n]); break;           // an element of itself
    case 10: if (n) v.insert(v.begin() + pos, v[n - 1]); break;
    case 11: v.shrink_to_fit(); break;
    }
    if (v.size() > 500)
      v.resize(10);
    h = h * 31 + digest(v);
  }
  std::printf("fuzz %llu\n", h);
}

static void strong() {
  std::vector<Counted> v;
  v.reserve(4);
  for (int i = 0; i < 4; i++)
    v.emplace_back(i);
  Counted extra(9);
  Counted::fuse = 0;
  CHECK_THROWS(v.push_back(extra), int);  // the growth keeps the old elements
  CHECK(v.size() == 4 && v[3].v == 3 && v.capacity() == 4);
  Counted::fuse = 2;
  CHECK_THROWS(std::vector<Counted>(v), int);
  CHECK(Counted::live == 5);
  Counted::fuse = -1;

  std::vector<ThrowingMove> t;
  t.reserve(3);
  for (int i = 0; i < 3; i++)
    t.emplace_back(i);
  Counted::fuse = 1;
  CHECK_THROWS(t.emplace_back(3), int);  // copies, so nothing moved
  CHECK(t.size() == 3 && t[0].v == 0 && t[2].v == 2);
  Counted::fuse = 1;
  CHECK_THROWS(t.reserve(100), int);
  CHECK(t.size() == 3 && t[1].v == 1 && t.capacity() == 3);
  Counted::fuse = -1;
}

int main() {
  std::vector<int> v;
  CHECK(v.empty() && v.data() == nullptr && v.begin() == v.end());
  for (int i = 0; i < 100; i++)
    v.push_back(i);
  CHECK(v.size() == 100 && v.front() == 0 && v.back() == 99 && v.at(5) == 5);
  CHECK_THROWS(v.at(100), std::out_of_range);
  CHECK_THROWS(v.reserve(std::size_t(-1) / 2), std::length_error);
  std::vector<int> w(v.rbegin(), v.rend());
  CHECK(w[0] == 99 && v < w && v != w && w > v);
  w = v;
  CHECK(v == w);
  w = {1, 2, 3};
  CHECK(w.size() == 3 && std::erase(w, 2) == 1 && w.size() == 2);
  CHECK(std::erase_if(v, [](int x) { return x % 2; }) == 50 && v.size() == 50);
  std::vector deduced(v.begin(), v.end());
  static_assert(std::is_same_v<decltype(deduced), std::vector<int>>);
  int codes[4] = {1, 2, 3, 4};
  std::vector<int> in(InputIt{codes}, InputIt{codes + 4});
  in.insert(in.begin() + 1, InputIt{codes}, InputIt{codes + 2});
  in.insert(in.end(), {7, 8});
  in.assign(InputIt{codes}, InputIt{codes + 2});
  std::printf("%llu\n", digest(in));

  std::vector<MoveOnly> m;
  for (int i = 0; i < 20; i++)
    m.emplace_back(i);
  m.insert(m.begin(), MoveOnly(100));
  m.erase(m.begin() + 1);
  std::vector<MoveOnly> m2 = std::move(m);
  CHECK(m.empty() && m2.size() == 20 && m2[0].v == 100 && m2[1].v == 1);

  std::vector<std::string> s{"a", "b"};
  for (int i = 0; i < 20; i++)
    s.push_back(s[i]);
  s.emplace(s.begin() + 1, 30, 'x');
  CHECK(s.size() == 23 && s[1].size() == 30 && s[2] == "b");

  {
    using V = std::vector<Counted, CountingAlloc<Counted>>;
    V a(5, Counted(1), CountingAlloc<Counted>(1));
    V b(a, CountingAlloc<Counted>(2));
    V c(std::move(a), CountingAlloc<Counted>(2));
    CHECK(c.size() == 5 && c.get_allocator().id == 2);
    b = std::move(c);
    a = b;
    a.swap(a);
    CHECK(a.size() == 5);
  }
  CHECK(AllocStats::blocks == 0 && AllocStats::bytes == 0 && Counted::live == 0);

  strong();
  CHECK(Counted::live == 0);
  fuzz<int>();
  fuzz<Counted>();
  fuzz<bool>();
  CHECK(Counted::live == 0);

  std::vector<bool> bits(70, true);
  bits[3] = false;
  bits.flip();
  CHECK(bits[3] && !bits[4] && bits.size() == 70 && bits.at(3));
  bits.push_back(true);
  bits[0].flip();
  CHECK(bits.back() && bits[0] && *bits.begin() && bits.end() - bits.begin() == 71);
  std::vector<bool> other = {true, false, true};
  CHECK(other < bits || bits < other);
  CHECK(std::hash<std::vector<bool>>()(other) == std::hash<std::vector<bool>>()({1, 0, 1}));
  std::printf("vector ok\n");
}
