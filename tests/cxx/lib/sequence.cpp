// <deque>, <list>, <forward_list>, <queue>, <stack> and <valarray>.
// std: c++20
#include <cmath>
#include <deque>
#include <forward_list>
#include <list>
#include <queue>
#include <stack>
#include <string>
#include <valarray>
#include <vector>
#include <test.h>

static unsigned rnd() {
  static unsigned s = 23;
  s = s * 1103515245 + 12345;
  return s >> 8;
}
static int value(int x) { return x; }
static int value(const Counted& x) { return x.v; }
template<class C> static unsigned long long digest(const C& c) {
  unsigned long long h = 1;
  for (auto& x : c)
    h = h * 131 + value(x);
  return h;
}

struct Big {
  int v;
  char pad[600];
  Big(int v) : v(v), pad{} {}
};

template<class T> static void deques(int steps) {
  std::deque<T> d;
  unsigned long long h = 0;
  for (int step = 0; step < steps; step++) {
    std::size_t n = d.size(), pos = n ? rnd() % (n + 1) : 0, len = rnd() % 8;
    int x = rnd() % 100;
    switch (rnd() % 14) {
    case 0: case 1: d.push_back(T(x)); break;
    case 2: case 3: d.push_front(T(x)); break;
    case 4: if (n) d.pop_back(); break;
    case 5: if (n) d.pop_front(); break;
    case 6: d.insert(d.begin() + pos, T(x)); break;
    case 7: d.insert(d.begin() + pos, (len + 1) * 20, T(x)); break;
    case 8: if (pos < n) d.erase(d.begin() + pos); break;
    case 9: d.erase(d.begin() + pos, d.begin() + pos + (n - pos) / 2); break;
    case 10: d.resize(n / 2 + len, T(x)); break;
    case 11: if (rnd() % 50 == 0) d.clear(); break;
    case 12: if (n) d.push_front(d[pos % n]); break;
    case 13: if (rnd() % 20 == 0) d.shrink_to_fit(); break;
    }
    if (d.size() > 3000)
      d.resize(100, T(0));
    if (step % 37 == 0) {
      h = h * 31 + digest(d) + d.size();
      CHECK(d.end() - d.begin() == std::ptrdiff_t(d.size()));
      if (!d.empty()) {
        std::size_t i = rnd() % d.size();
        auto it = d.begin() + i;
        CHECK(value(*it) == value(d[i]) && it - d.begin() == std::ptrdiff_t(i));
        it -= i;
        CHECK(it == d.begin() && value(d.rbegin()[d.size() - 1 - i]) == value(d[i]));
      }
    }
  }
  std::printf("deque %llu\n", h);
}

template<class L> static void show(const L& l) {
  for (int x : l)
    std::printf("%d ", x);
  std::printf("| ");
}

static void lists() {
  std::list<int> a{5, 2, 8, 2, 1, 1, 9}, b{7, 3};
  a.sort();
  b.sort();
  show(a);
  a.merge(b);
  show(a);
  CHECK(b.empty() && a.size() == 9 && a.unique() == 2);
  a.reverse();
  show(a);
  b = {100, 101, 102};
  a.splice(a.begin(), b, ++b.begin());
  a.splice(a.end(), b, b.begin(), b.end());
  show(a);
  CHECK(b.empty() && a.size() == 10);
  CHECK(a.remove(a.front()) == 1 && std::erase_if(a, [](int x) { return x > 50; }) == 2);
  a.insert(++a.begin(), 3, 4);
  a.emplace_front(0);
  a.resize(6);
  show(a);
  CHECK(a.back() == 7 || a.back() != 0);
  std::list<int> c = a;
  CHECK(c == a && !(c < a));
  c.swap(b);
  CHECK(c.empty() && b == a);
  std::printf("\n");

  std::forward_list<int> f{5, 2, 8, 2, 1, 1, 9}, g{7, 3};
  f.sort();
  g.sort();
  f.merge(g);
  show(f);
  CHECK(g.empty() && f.unique() == 2);
  f.reverse();
  show(f);
  g = {100, 101, 102};
  f.splice_after(f.before_begin(), g, g.begin());
  f.splice_after(f.begin(), g);
  show(f);
  CHECK(g.empty() && f.remove(101) == 1 && std::erase_if(f, [](int x) { return x > 50; }) == 2);
  f.insert_after(f.begin(), 3, 4);
  f.push_front(0);
  f.erase_after(f.begin());
  f.resize(6);
  f.resize(8, -1);
  show(f);
  g.splice_after(g.before_begin(), f, f.begin(), f.end());
  show(f);
  show(g);
  std::printf("\n");

  std::list<int> big;
  std::forward_list<int> fbig;
  for (int i = 0; i < 2000; i++) {
    big.push_back(rnd() % 500);
    fbig.push_front(big.back());
  }
  big.sort();
  fbig.sort();
  CHECK(std::equal(big.begin(), big.end(), fbig.begin()));
  std::printf("%llu\n", digest(big));

  std::list<MoveOnly> mo;
  mo.emplace_back(1);
  mo.push_front(MoveOnly(2));
  auto mo2 = std::move(mo);
  CHECK(mo2.front().v == 2 && mo.empty());
  std::forward_list<MoveOnly> fm;
  fm.emplace_front(1);
  auto fm2 = std::move(fm);
  CHECK(fm2.front().v == 1 && fm.empty());
}

template<class C> static void allocators() {
  using A = CountingAlloc<Counted>;
  C x((A(1)));
  for (int i = 0; i < 1000; i++)
    x.emplace_front(i);
  C y(x, A(2));
  C z(std::move(x), A(2));
  CHECK(z.get_allocator().id == 2 && y == z);
  y = std::move(z);
  y = C(y);
  Counted::fuse = 500;
  CHECK_THROWS(C(y, A(3)), int);
  Counted::fuse = -1;
}

static void adaptors() {
  std::queue<int> q;
  for (int i = 0; i < 5; i++)
    q.push(i);
  q.emplace(5);
  q.pop();
  CHECK(q.front() == 1 && q.back() == 5 && q.size() == 5 && !q.empty());
  std::stack<int, std::vector<int>> s;
  s.push(1);
  s.emplace(2);
  CHECK(s.top() == 2);
  s.pop();
  CHECK(s.top() == 1 && s.size() == 1);
  std::priority_queue<int> p;
  std::priority_queue<int, std::deque<int>, std::greater<int>> low;
  for (int i = 0; i < 200; i++) {
    int x = rnd() % 1000;
    p.push(x);
    low.emplace(x);
  }
  unsigned long long h = 0;
  while (!p.empty()) {
    h = h * 31 + p.top() * 7 + low.top();
    p.pop();
    low.pop();
  }
  std::printf("queues %llu\n", h);
}

static void print(const std::valarray<double>& v) {
  for (double x : v)
    std::printf("%g ", x);
  std::printf("| ");
}

static void valarrays() {
  std::valarray<double> a{1, 2, 3, 4, 5, 6}, b(2.0, 6);
  print(a + b);
  print(a * 2.0 - b / a);
  print(-a);
  print(std::sqrt(a));
  print(std::pow(a, 2.0));
  std::printf("\n%g %g %g\n", a.sum(), a.min(), a.max());
  print(a.shift(2));
  print(a.shift(-1));
  print(a.cshift(2));
  print(a.cshift(-1));
  std::printf("\n");
  std::valarray<bool> odd = a == 1.0 || a > 4.0;
  print(a[odd]);
  print(a[std::slice(1, 3, 2)]);
  print(a[std::valarray<std::size_t>{5, 0, 0}]);
  print(a[std::gslice(0, {2, 2}, {3, 1})]);
  std::printf("\n");
  a[std::slice(0, 3, 2)] *= std::valarray<double>{10, 10, 10};
  print(a);
  a[odd] = 0.0;
  print(a);
  a[std::valarray<std::size_t>{1, 2}] = std::valarray<double>{7, 8};
  print(a);
  a.resize(2, 1.5);
  print(a.apply([](double x) { return x * 3; }));
  std::printf("\n");
}

int main() {
  deques<int>(30000);
  deques<Counted>(8000);
  CHECK(Counted::live == 0);
  {
    std::deque<Big> d;
    for (int i = 0; i < 200; i++) {
      d.emplace_back(i);
      d.emplace_front(-i);
    }
    CHECK(d.size() == 400 && d[0].v == -199 && d[399].v == 199);
  }
  std::deque<std::string> ds{"a", "b"};
  ds.emplace(ds.begin() + 1, 20, 'x');
  CHECK(ds.at(1).size() == 20 && ds.front() == "a" && ds.back() == "b");
  CHECK_THROWS(ds.at(3), std::out_of_range);
  lists();
  allocators<std::deque<Counted, CountingAlloc<Counted>>>();
  allocators<std::list<Counted, CountingAlloc<Counted>>>();
  CHECK(AllocStats::blocks == 0 && Counted::live == 0);
  adaptors();
  valarrays();
}
