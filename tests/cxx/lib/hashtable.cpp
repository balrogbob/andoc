// <unordered_map> and <unordered_set>. Only what does not depend on the
// iteration order is printed.
// std: c++20
#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <test.h>

static unsigned rnd() {
  static unsigned s = 17;
  s = s * 1103515245 + 12345;
  return s >> 8;
}

template<class C> static unsigned long long digest(const C& c) {
  unsigned long long h = c.size();
  for (int x : c)
    h += (x + 1ull) * (x + 7ull) * 2654435761u;
  return h;
}

// Buckets agree with the list.
template<class C> static void check(const C& c) {
  std::size_t n = 0;
  for (std::size_t b = 0; b < c.bucket_count(); b++) {
    for (auto i = c.begin(b); i != c.end(b); ++i)
      CHECK(c.bucket(*i) == b);
    n += c.bucket_size(b);
  }
  CHECK(n == c.size() && std::distance(c.begin(), c.end()) == std::ptrdiff_t(c.size()));
  CHECK(c.load_factor() <= c.max_load_factor() + 0.001f);
  // Equal keys are adjacent.
  for (auto i = c.begin(); i != c.end();) {
    std::size_t same = 0;
    auto r = c.equal_range(*i);
    for (auto j = r.first; j != r.second; ++j, ++i)
      same++;
    CHECK(same == c.count(*r.first));
  }
}

struct BadHash {
  std::size_t operator()(int k) const { return k % 4; }
};

template<class S> static void fuzz(int range) {
  S s;
  unsigned long long h = 0;
  for (int step = 0; step < 20000; step++) {
    int k = rnd() % range;
    switch (rnd() % 8) {
    case 0: case 1: s.insert(k); break;
    case 2: s.emplace(k); break;
    case 3: s.erase(k); break;
    case 4: {
      auto i = s.find(k);
      if (i != s.end()) s.erase(i);
      break;
    }
    case 5: if (rnd() % 50 == 0) s.rehash(rnd() % 500); break;
    case 6: {
      auto nh = s.extract(k);
      if (nh && rnd() % 2) {
        nh.value() = (k + 1) % range;
        s.insert(std::move(nh));
      }
      break;
    }
    case 7:
      if (rnd() % 100 == 0 && !s.empty()) {
        auto first = s.begin();
        std::advance(first, rnd() % s.size());
        auto last = first;
        for (int n = rnd() % 5; n && last != s.end(); n--)
          ++last;
        s.erase(first, last);
        s.clear();
      }
      break;
    }
    if (step % 499 == 0) {
      check(s);
      h = h * 31 + s.count(k) + (s.find(k) == s.end());
      S copy(s);
      CHECK(copy == s);
      check(copy);
      S moved(std::move(copy));
      CHECK(moved == s && copy.empty());
      check(moved);
      copy = moved;
      S empty;
      empty.swap(moved);
      check(empty);
      CHECK(moved.empty() && empty == s);
    }
  }
  std::printf("fuzz %zu\n", s.size() < 100000 ? std::size_t(1) : s.size());
}

// The same operations on the same library must give the same contents.
template<class S> static void contents(int range) {
  S s;
  for (int step = 0; step < 5000; step++) {
    int k = rnd() % range;
    if (rnd() % 3)
      s.insert(k);
    else
      s.erase(k);
  }
  std::printf("contents %zu %llu\n", s.size(), digest(s));
}

int main() {
  std::unordered_map<std::string, int> m{{"one", 1}, {"two", 2}, {"one", 11}};
  CHECK(m.size() == 2 && m["one"] == 1 && m.at("two") == 2);
  CHECK_THROWS(m.at("four"), std::out_of_range);
  m["four"] = 4;
  CHECK(!m.insert({"one", 7}).second && m.insert_or_assign("one", 7).first->second == 7);
  CHECK(!m.try_emplace("two", 22).second && m.try_emplace("five", 5).second);
  CHECK(m.emplace("six", 6).second && !m.emplace("six", 66).second);
  CHECK(m.count("six") == 1 && m.find("seven") == m.end() && m.erase("six") == 1);
  auto mn = m.extract("one");
  mn.key() = "uno";
  CHECK(m.insert(std::move(mn)).inserted && m["uno"] == 7);
  auto other = m;
  CHECK(other == m);
  other["uno"]++;
  CHECK(other != m);
  std::erase_if(other, [](const auto& p) { return p.second > 4; });
  CHECK(other.size() == 2);

  // References stay valid while the table grows.
  std::unordered_map<int, int> grow;
  std::vector<int*> where;
  for (int i = 0; i < 2000; i++)
    where.push_back(&(grow[i] = i));
  for (int i = 0; i < 2000; i++)
    CHECK(where[i] == &grow.at(i) && *where[i] == i);
  grow.reserve(100000);
  CHECK(grow.bucket_count() >= 100000 && where[7] == &grow.at(7));

  std::unordered_multimap<int, std::string> mm;
  for (int i = 0; i < 300; i++)
    mm.insert({i % 7, std::to_string(i)});
  CHECK(mm.size() == 300 && mm.count(3) == 43);
  auto copy = mm;
  CHECK(copy == mm);
  std::vector<std::string> values;
  for (auto r = mm.equal_range(3); r.first != r.second; ++r.first)
    values.push_back(r.first->second);
  std::sort(values.begin(), values.end());
  CHECK(values.size() == 43 && values[0] == "10");
  CHECK(mm.erase(3) == 43 && mm.size() == 257 && copy != mm);

  std::unordered_set<int> a{1, 2, 3}, b{3, 4};
  a.merge(b);
  CHECK(a.size() == 4 && b.size() == 1 && b.count(3) == 1);
  std::unordered_multiset<int> ms{1, 1, 2};
  ms.merge(a);
  CHECK(a.empty() && ms.size() == 7 && ms.count(1) == 3);
  auto result = a.insert(ms.extract(4));
  CHECK(result.inserted && *result.position == 4);

  {
    using A = CountingAlloc<std::pair<const int, Counted>>;
    using M = std::unordered_map<int, Counted, std::hash<int>, std::equal_to<int>, A>;
    M x(0, std::hash<int>(), std::equal_to<int>(), A(1));
    for (int i = 0; i < 30; i++)
      x.emplace(i, i);
    M y(x, A(2));
    M z(std::move(x), A(2));
    CHECK(z.size() == 30 && z.get_allocator().id == 2);
    y = std::move(z);
    Counted::fuse = 10;
    CHECK_THROWS(M(y, y.get_allocator()), int);
    std::pair<const int, Counted> item(99, Counted(1));
    Counted::fuse = 0;
    CHECK_THROWS(y.insert(item), int);
    CHECK(y.size() == 30);
    Counted::fuse = -1;
  }
  CHECK(AllocStats::blocks == 0 && Counted::live == 0);

  std::unordered_map<int, MoveOnly> mo;
  mo.try_emplace(1, 10);
  mo[2] = MoveOnly(20);
  auto mo2 = std::move(mo);
  CHECK(mo2.at(2).v == 20 && mo.empty());
  std::unordered_set deduced{3, 1};
  CHECK(deduced.size() == 2);

  fuzz<std::unordered_set<int>>(50);
  fuzz<std::unordered_set<int>>(3000);
  fuzz<std::unordered_multiset<int>>(40);
  fuzz<std::unordered_multiset<int>>(2000);
  fuzz<std::unordered_set<int, BadHash>>(100);
  fuzz<std::unordered_multiset<int, BadHash>>(100);
  contents<std::unordered_set<int>>(1000);
  contents<std::unordered_multiset<int>>(100);
}
