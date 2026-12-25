// <memory>.
#include <memory>
#include <new>
#include <utility>
#include <test.h>

struct Node : std::enable_shared_from_this<Node> {
  static inline int live = 0;
  int v;
  Node(int v = 0) : v(v) { ++live; }
  virtual ~Node() { --live; }
};
struct Sub : Node {
  Sub(int v) : Node(v) {}
};
struct Empty { void operator()(int* p) const { delete p; } };
struct Stateful {
  int* count;
  void operator()(int* p) const {
    ++*count;
    delete p;
  }
};

static void unique() {
  static_assert(sizeof(std::unique_ptr<int>) == sizeof(int*));
  static_assert(sizeof(std::unique_ptr<int, Empty>) == sizeof(int*));
  static_assert(!std::is_copy_constructible_v<std::unique_ptr<int>>);
  std::unique_ptr<Node> a = std::make_unique<Node>(1);
  std::unique_ptr<Node> b = std::move(a);
  CHECK(!a && b && b->v == 1 && (*b).v == 1 && a == nullptr && nullptr != b);
  std::unique_ptr<Node> c = std::make_unique<Sub>(2);
  b.swap(c);
  CHECK(b->v == 2 && c->v == 1);
  b.reset();
  CHECK(Node::live == 1);
  Node* raw = c.release();
  CHECK(!c);
  delete raw;
  int deletions = 0;
  {
    std::unique_ptr<int, Stateful> s(new int(1), Stateful{&deletions});
    std::unique_ptr<int, Stateful> t = std::move(s);
    t = std::unique_ptr<int, Stateful>(new int(2), Stateful{&deletions});
  }
  CHECK(deletions == 2);
  std::unique_ptr<int[]> arr = std::make_unique<int[]>(4);
  CHECK(arr[3] == 0);
  arr.reset(new int[2]{1, 2});
  CHECK(arr[1] == 2);
  CHECK(std::hash<std::unique_ptr<int[]>>()(arr) == std::hash<int*>()(arr.get()));
}

static void shared() {
  auto a = std::make_shared<Node>(3);
  std::shared_ptr<Node> b = a;
  CHECK(a.use_count() == 2 && b->v == 3 && a == b);
  std::shared_ptr<Node> c = std::move(b);
  CHECK(!b && b.use_count() == 0 && c.use_count() == 2);
  std::weak_ptr<Node> w = c;
  CHECK(!w.expired() && w.use_count() == 2 && w.lock()->v == 3);
  auto d = c->shared_from_this();
  CHECK(d.use_count() == 3);
  a.reset();
  c.reset();
  d = nullptr;
  CHECK(w.expired() && !w.lock() && Node::live == 0);
  CHECK_THROWS(std::shared_ptr<Node>(w), std::bad_weak_ptr);

  std::shared_ptr<Sub> s(new Sub(4));
  std::shared_ptr<Node> base = s;
  CHECK(std::static_pointer_cast<Sub>(base)->v == 4);
  CHECK(std::dynamic_pointer_cast<Sub>(base).use_count() == 3);
  CHECK(!std::dynamic_pointer_cast<Sub>(std::make_shared<Node>()));
  CHECK(std::const_pointer_cast<const Node>(base)->v == 4);
  CHECK(s->shared_from_this()->v == 4);
  std::shared_ptr<int> alias(base, &base->v);
  s.reset();
  base.reset();
  CHECK(*alias == 4 && Node::live == 1);
  alias.reset();
  CHECK(Node::live == 0);

  int deletions = 0;
  {
    std::shared_ptr<int> x(new int(1), Stateful{&deletions});
    CHECK(std::get_deleter<Stateful>(x) != nullptr && std::get_deleter<Empty>(x) == nullptr);
    std::shared_ptr<int> y(x);
    x.reset(new int(2), Stateful{&deletions});
    CHECK(deletions == 0 && *x == 2 && *y == 1);
  }
  CHECK(deletions == 2);
  std::shared_ptr<int> from_unique = std::make_unique<int>(9);
  CHECK(*from_unique == 9 && from_unique.use_count() == 1);
  std::unique_ptr<int, Stateful> u(new int(5), Stateful{&deletions});
  from_unique = std::move(u);
  from_unique.reset();
  CHECK(deletions == 3 && !u);
  std::shared_ptr<int> null(nullptr, [&](int*) { ++deletions; });
  CHECK(!null && null.use_count() == 1);
  null.reset();
  CHECK(deletions == 4);
  std::shared_ptr<int[]> arr(new int[3]{1, 2, 3});
  CHECK(arr[2] == 3);
  CHECK(!arr.owner_before(arr));

  {
    CountingAlloc<Node> al(1);
    auto n = std::allocate_shared<Node>(al, 5);
    std::weak_ptr<Node> weak = n;
    CHECK(AllocStats::blocks == 1);
    n.reset();
    CHECK(AllocStats::blocks == 1 && Node::live == 0);
  }
  CHECK(AllocStats::blocks == 0 && AllocStats::bytes == 0);

  Counted::fuse = 0;
  Counted src(1);
  CHECK_THROWS(std::make_shared<Counted>(src), int);
  Counted::fuse = -1;
}

static void raw() {
  std::allocator<Counted> al;
  using T = std::allocator_traits<std::allocator<Counted>>;
  static_assert(std::is_same_v<T::pointer, Counted*>);
  static_assert(std::is_same_v<T::rebind_alloc<int>, std::allocator<int>>);
  static_assert(std::is_same_v<std::allocator_traits<CountingAlloc<int>>::rebind_alloc<char>,
                               CountingAlloc<char>>);
  Counted* p = T::allocate(al, 4);
  Counted src[4] = {1, 2, 3, 4};
  std::uninitialized_copy(src, src + 4, p);
  CHECK(p[3].v == 4 && Counted::live == 8);
  std::destroy(p, p + 4);
  Counted::fuse = 2;
  CHECK_THROWS(std::uninitialized_copy(src, src + 4, p), int);
  CHECK(Counted::live == 4);
  Counted::fuse = 3;
  CHECK_THROWS(std::uninitialized_fill_n(p, 4, src[0]), int);
  CHECK(Counted::live == 4);
  Counted::fuse = -1;
  std::uninitialized_move(src, src + 2, p);
  std::uninitialized_value_construct_n(p + 2, 2);
  CHECK(p[0].v == 1 && src[0].v == -1 && p[3].v == 0);
  std::destroy_n(p, 4);
  T::construct(al, p, 11);
  CHECK(p->v == 11);
  T::destroy(al, p);
  T::deallocate(al, p, 4);
  CHECK(T::max_size(al) > 1000);

  int x = 0;
  CHECK(std::addressof(x) == &x && std::pointer_traits<int*>::pointer_to(x) == &x);
  char space[64];
  void* at = space + 1;
  std::size_t left = 63;
  CHECK(std::align(8, 16, at, left) && reinterpret_cast<std::size_t>(at) % 8 == 0);
  CHECK(!std::align(8, 100, at, left));
}

// A private base is not used, nor an error.
class Private : std::enable_shared_from_this<Private> {
public:
  int v = 3;
};

int main() {
  CHECK(std::shared_ptr<Private>(new Private)->v == 3 && std::make_shared<Private>()->v == 3);
  unique();
  shared();
  raw();
  CHECK(Node::live == 0 && Counted::live == 0);
  std::printf("memory ok\n");
}

// shared_ptr<void> from every source.
void void_pointers(int* p) {
  std::shared_ptr<void> a(p, [](void*) {});
  std::shared_ptr<void> b(new int);
  std::shared_ptr<void> c = std::make_shared<int>(1);
  a.reset(p, [](void*) {});
  std::shared_ptr<const void> d(a);
  // Assigning from a pointer with the same owner changes the pointer only.
  auto pair = std::make_shared<std::pair<int, int>>(1, 2);
  std::shared_ptr<int> x(pair, &pair->first), y(pair, &pair->second);
  x = y;
  CHECK(*x == 2 && pair.use_count() == 3);
}
