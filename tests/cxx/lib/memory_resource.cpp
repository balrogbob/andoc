// <memory_resource>.
#include <cstdint>
#include <cstdio>
#include <deque>
#include <list>
#include <map>
#include <memory_resource>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct Counting : std::pmr::memory_resource {
  long now = 0, calls = 0;
  void* do_allocate(size_t n, size_t align) override {
    now += long(n);
    calls++;
    return std::pmr::new_delete_resource()->allocate(n, align);
  }
  void do_deallocate(void* p, size_t n, size_t align) override {
    now -= long(n);
    std::pmr::new_delete_resource()->deallocate(p, n, align);
  }
  bool do_is_equal(const memory_resource& o) const noexcept override { return this == &o; }
};
struct Named {
  using allocator_type = std::pmr::polymorphic_allocator<char>;
  std::pmr::string s;
  Named(const char* p, allocator_type a = {}) : s(p, a) {}
  Named(const Named& o, allocator_type a = {}) : s(o.s, a) {}
};

static void fill(std::pmr::memory_resource* r, const char* what) {
  std::pmr::map<int, std::pmr::string> m(r);
  std::pmr::unordered_map<std::pmr::string, std::pmr::vector<int>> u(r);
  std::pmr::list<Named> l(r);
  std::pmr::vector<std::pmr::vector<long>> v(r);
  size_t sum = 0;
  for (int i = 0; i < 300; i++) {
    m[i] = "a string that is too long for the object itself";
    u[m[i / 2]].push_back(i);
    l.emplace_back("another string that needs memory of its own");
    v.emplace_back(size_t(i), 7L);
    if (i % 3 == 0) {
      m.erase(i / 2);
      l.pop_front();
    }
  }
  for (auto& x : v)
    for (long y : x)
      sum += size_t(y);
  bool same = m.begin()->second.get_allocator().resource() == r && l.front().s.get_allocator().resource() == r &&
              v.back().get_allocator().resource() == r && u.begin()->second.get_allocator().resource() == r;
  printf("%s %zu %zu %zu %zu %d\n", what, m.size(), u.size(), l.size(), sum, same);
}

int main() {
  Counting c;
  fill(&c, "counting");
  printf("%ld\n", c.now);
  {
    std::pmr::monotonic_buffer_resource mono(&c);
    fill(&mono, "monotonic");
    printf("%d\n", c.now > 0);
    mono.release();
    printf("%ld\n", c.now);
    std::pmr::unsynchronized_pool_resource pool(&c);
    fill(&pool, "pool");
    printf("%d\n", c.now > 0);
    void* p = pool.allocate(1 << 20, 64);
    void* q = pool.allocate(3 << 20, 4096);
    void* s = pool.allocate(24, 32);
    printf("%d%d%d\n", int(uintptr_t(p) % 64), int(uintptr_t(q) % 4096), int(uintptr_t(s) % 32));
    pool.deallocate(p, 1 << 20, 64);
    pool.deallocate(s, 24, 32);
    printf("%d\n", pool.allocate(20, 32) == s);
    std::pmr::synchronized_pool_resource shared(std::pmr::pool_options{100, 256}, &c);
    std::thread t[4];
    for (auto& x : t)
      x = std::thread([&] {
        for (int i = 0; i < 2000; i++) {
          void* a = shared.allocate(size_t(i % 200 + 1));
          shared.deallocate(a, size_t(i % 200 + 1));
        }
      });
    for (auto& x : t)
      x.join();
  }
  printf("%ld\n", c.now);
  char buffer[256];
  std::pmr::monotonic_buffer_resource small(buffer, sizeof buffer, std::pmr::null_memory_resource());
  std::pmr::vector<char> v(100, 'x', &small);
  printf("%d\n", v.data() >= buffer && v.data() < buffer + sizeof buffer);
  try {
    v.resize(1000);
    puts("no");
  } catch (const std::bad_alloc&) {
    puts("bad_alloc");
  }
  auto* old = std::pmr::set_default_resource(&c);
  printf("%d\n", old == std::pmr::new_delete_resource());
  std::pmr::deque<std::pmr::string> d;
  d.emplace_back("the default resource is used by this container");
  std::pmr::deque<std::pmr::string> e(d, old);
  printf("%d %d %d\n", d.get_allocator().resource() == &c, d == e, d.get_allocator() == e.get_allocator());
  std::pmr::set_default_resource(nullptr);
  printf("%d\n", std::pmr::get_default_resource() == old);
  std::pmr::vector<std::pair<std::pmr::string, int>> pairs(&c);
  pairs.emplace_back("the pair's string gets the allocator too", 1);
  pairs.push_back({"and so does this one, which is moved into it", 2});
  pairs.emplace_back();
  printf("%d %d\n", pairs[0].first.get_allocator().resource() == &c, pairs[1].first.get_allocator().resource() == &c);
}
