// <map> and <set>.
// std: c++20
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <test.h>

static unsigned rnd() {
  static unsigned s = 11;
  s = s * 1103515245 + 12345;
  return s >> 8;
}

template<class C> static unsigned long long digest(const C& c) {
  unsigned long long h = c.size();
  for (int x : c)
    h = h * 131 + x;
  for (auto i = c.rbegin(); i != c.rend(); ++i)
    h = h * 7 + *i;
  return h;
}

template<class S> static void fuzz(int range) {
  S s;
  unsigned long long h = 0;
  for (int step = 0; step < 20000; step++) {
    int k = rnd() % range;
    switch (rnd() % 10) {
    case 0: case 1: s.insert(k); break;
    case 2: s.insert(s.lower_bound(k), k); break;
    case 3: s.insert(s.end(), k); break;
    case 4: s.emplace_hint(s.begin(), k); break;
    case 5: s.erase(k); break;
    case 6: if (!s.empty()) s.erase(s.begin()); break;
    case 7: if (!s.empty()) s.erase(--s.end()); break;
    case 8: {
      auto a = s.lower_bound(k);
      if (a != s.end()) s.erase(a);
      break;
    }
    case 9: if (rnd() % 20 == 0) s.erase(s.lower_bound(k), s.upper_bound(k + 5)); break;
    }
    if (step % 97 == 0) {
      h = h * 31 + digest(s) + s.count(k) + (s.find(k) == s.end());
      S copy(s);
      CHECK(copy == s);
      S moved(std::move(copy));
      CHECK(moved == s && copy.empty() && copy.begin() == copy.end());
      copy = moved;
      copy.swap(moved);
      S empty;
      empty.swap(moved);
      CHECK(moved.empty() && empty == s);
    }
  }
  std::printf("fuzz %llu %zu\n", h, s.size());
}

struct Cmp {
  int sign;
  explicit Cmp(int s) : sign(s) {}
  bool operator()(int a, int b) const { return sign > 0 ? a < b : b < a; }
};

int main() {
  std::map<std::string, int> m{{"one", 1}, {"two", 2}, {"three", 3}, {"one", 11}};
  CHECK(m.size() == 3 && m["one"] == 1 && m.at("two") == 2);
  CHECK_THROWS(m.at("four"), std::out_of_range);
  m["four"] = 4;
  for (auto& [k, v] : m)
    std::printf("%s=%d ", k.c_str(), v);
  std::printf("\n");
  CHECK(!m.insert({"one", 7}).second && m.insert_or_assign("one", 7).first->second == 7);
  CHECK(!m.insert_or_assign("one", 8).second && m["one"] == 8);
  CHECK(!m.try_emplace("two", 22).second && m.try_emplace("five", 5).second);
  CHECK(m.emplace("six", 6).second && !m.emplace("six", 66).second);
  CHECK(m.count("six") == 1 && m.find("seven") == m.end() && m.erase("six") == 1);
  auto range = m.equal_range("one");
  CHECK(range.first->first == "one" && std::distance(range.first, range.second) == 1);
  CHECK(m.lower_bound("p")->first == "three" && m.upper_bound("one")->first == "three");

  std::map<std::string, int, std::less<>> t{{"a", 1}, {"b", 2}};
  std::string_view key = "b";
  CHECK(t.find(key)->second == 2 && t.count(key) == 1 && t.lower_bound(key) != t.end());

  std::multimap<int, std::string> mm;
  for (int i = 0; i < 12; i++)
    mm.insert({i % 3, std::to_string(i)});
  mm.emplace_hint(mm.begin(), 1, "front");
  mm.emplace_hint(mm.end(), 1, "back");
  mm.emplace(0, "zero");
  for (auto& p : mm)
    std::printf("%d:%s ", p.first, p.second.c_str());
  std::printf("\n%zu %zu\n", mm.count(1), mm.erase(2));

  std::set<int> a{5, 1, 3}, b{3, 4};
  a.merge(b);
  CHECK(a.size() == 4 && b.size() == 1 && *b.begin() == 3);
  std::multiset<int> ms{1, 1, 2};
  ms.merge(a);
  CHECK(a.empty() && ms.size() == 7 && ms.count(1) == 3 && ms.count(3) == 1);
  auto nh = ms.extract(1);
  CHECK(!nh.empty() && nh.value() == 1 && ms.count(1) == 2);
  nh.value() = 9;
  ms.insert(std::move(nh));
  CHECK(nh.empty() && *ms.rbegin() == 9);
  std::set<int> u{1, 2};
  auto result = u.insert(ms.extract(9));
  CHECK(result.inserted && *result.position == 9 && result.node.empty());
  result = u.insert(ms.extract(1));
  CHECK(!result.inserted && !result.node.empty() && *result.position == 1);
  auto mn = m.extract("one");
  mn.key() = "uno";
  mn.mapped() = 100;
  CHECK(m.insert(std::move(mn)).inserted && m["uno"] == 100);

  std::set<int, Cmp> down(Cmp(-1));
  for (int i = 0; i < 10; i++)
    down.insert(i);
  CHECK(*down.begin() == 9);
  auto copy = down;
  copy.insert(100);
  CHECK(*copy.begin() == 100);

  {
    using M = std::map<int, Counted, std::less<int>,
                       CountingAlloc<std::pair<const int, Counted>>>;
    M x{std::less<int>(), CountingAlloc<std::pair<const int, Counted>>(1)};
    for (int i = 0; i < 30; i++)
      x.emplace(i, i);
    M y(x, CountingAlloc<std::pair<const int, Counted>>(2));
    M z(std::move(x), CountingAlloc<std::pair<const int, Counted>>(2));
    CHECK(z.size() == 30 && z.get_allocator().id == 2);
    y = std::move(z);
    Counted::fuse = 10;
    CHECK_THROWS(M(y, y.get_allocator()), int);
    Counted::fuse = -1;
    Counted::fuse = 0;
    std::pair<const int, Counted> item(99, Counted(1));
    Counted::fuse = 0;
    CHECK_THROWS(y.insert(item), int);
    CHECK(y.size() == 30);
    Counted::fuse = -1;
  }
  CHECK(AllocStats::blocks == 0 && Counted::live == 0);

  std::map<int, MoveOnly> mo;
  mo.try_emplace(1, 10);
  mo[2] = MoveOnly(20);
  auto mo2 = std::move(mo);
  CHECK(mo2.at(2).v == 20 && mo.empty());

  std::map deduced{std::pair{1, 2}};
  std::set deduced_set{3, 1};
  CHECK(deduced.begin()->second == 2 && *deduced_set.begin() == 1);
  CHECK(deduced_set < std::set<int>({1, 4}) && deduced_set != std::set<int>());

  fuzz<std::set<int>>(50);
  fuzz<std::set<int>>(3000);
  fuzz<std::multiset<int>>(40);
  fuzz<std::multiset<int>>(2000);
}
