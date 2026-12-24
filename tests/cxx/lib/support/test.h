// Shared by the library tests, which also compile against libstdc++.
#ifndef LIB_TEST_H
#define LIB_TEST_H

#include <cstdio>
#include <cstdlib>

#define CHECK(x) ((x) ? (void)0 : fail(__FILE__, __LINE__, #x))
#define CHECK_THROWS(expr, type)        \
  do {                                  \
    bool caught = false;                \
    try {                               \
      (void)(expr);                     \
    } catch (const type&) {             \
      caught = true;                    \
    }                                   \
    CHECK(caught && #expr);             \
  } while (0)

inline void fail(const char* file, int line, const char* what) {
  std::printf("%s:%d: check failed: %s\n", file, line, what);
  std::fflush(stdout);
  std::abort();
}

// Counts the live objects; a copy throws when the countdown reaches zero.
struct Counted {
  static inline int live = 0;
  static inline int copies = 0;
  static inline int moves = 0;
  static inline int fuse = -1;
  int v;
  Counted(int v = 0) : v(v) { ++live; }
  Counted(const Counted& o) : v(o.v) {
    burn();
    ++live;
    ++copies;
  }
  Counted(Counted&& o) noexcept : v(o.v) {
    o.v = -1;
    ++live;
    ++moves;
  }
  Counted& operator=(const Counted& o) {
    burn();
    v = o.v;
    ++copies;
    return *this;
  }
  Counted& operator=(Counted&& o) noexcept {
    v = o.v;
    o.v = -1;
    ++moves;
    return *this;
  }
  ~Counted() { --live; }
  static void burn() {
    if (fuse >= 0 && fuse-- == 0)
      throw 42;
  }
  friend bool operator==(const Counted& a, const Counted& b) { return a.v == b.v; }
  friend bool operator<(const Counted& a, const Counted& b) { return a.v < b.v; }
};

struct MoveOnly {
  int v;
  MoveOnly(int v = 0) : v(v) {}
  MoveOnly(MoveOnly&& o) noexcept : v(o.v) { o.v = -1; }
  MoveOnly& operator=(MoveOnly&& o) noexcept {
    v = o.v;
    o.v = -1;
    return *this;
  }
  MoveOnly(const MoveOnly&) = delete;
  MoveOnly& operator=(const MoveOnly&) = delete;
  friend bool operator==(const MoveOnly& a, const MoveOnly& b) { return a.v == b.v; }
  friend bool operator<(const MoveOnly& a, const MoveOnly& b) { return a.v < b.v; }
};

// Counts allocations and checks that each is given back with its size.
struct AllocStats {
  static inline long blocks = 0;
  static inline long bytes = 0;
};
template<class T>
struct CountingAlloc {
  using value_type = T;
  int id;
  CountingAlloc(int id = 0) : id(id) {}
  template<class U> CountingAlloc(const CountingAlloc<U>& o) : id(o.id) {}
  T* allocate(decltype(sizeof 0) n) {
    AllocStats::blocks++;
    AllocStats::bytes += n * sizeof(T);
    return static_cast<T*>(::operator new(n * sizeof(T)));
  }
  void deallocate(T* p, decltype(sizeof 0) n) {
    AllocStats::blocks--;
    AllocStats::bytes -= n * sizeof(T);
    ::operator delete(p);
  }
  template<class U> bool operator==(const CountingAlloc<U>& o) const { return id == o.id; }
  template<class U> bool operator!=(const CountingAlloc<U>& o) const { return id != o.id; }
};

// Input and forward iterators over an int array, to exercise the weaker paths.
#include <iterator>
template<class Category>
struct IterOf {
  using iterator_category = Category;
  using value_type = int;
  using difference_type = decltype((char*)0 - (char*)0);
  using pointer = int*;
  using reference = int&;
  int* p;
  int& operator*() const { return *p; }
  IterOf& operator++() {
    ++p;
    return *this;
  }
  IterOf operator++(int) {
    IterOf t = *this;
    ++p;
    return t;
  }
  IterOf& operator--() {
    --p;
    return *this;
  }
  IterOf operator--(int) {
    IterOf t = *this;
    --p;
    return t;
  }
  bool operator==(const IterOf& o) const { return p == o.p; }
  bool operator!=(const IterOf& o) const { return p != o.p; }
};
using InputIt = IterOf<std::input_iterator_tag>;
using ForwardIt = IterOf<std::forward_iterator_tag>;
using BidirIt = IterOf<std::bidirectional_iterator_tag>;

#endif
