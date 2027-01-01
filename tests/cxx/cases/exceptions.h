// What the tests of exceptions share.
#pragma once
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
namespace std {
class exception {
public:
  exception() noexcept {}
  virtual ~exception();
  virtual const char *what() const noexcept;
};
typedef void (*terminate_handler)();
terminate_handler set_terminate(terminate_handler) noexcept;
[[noreturn]] void terminate() noexcept;
bool uncaught_exception() noexcept;
int uncaught_exceptions() noexcept;
} // namespace std
namespace std {
typedef ::size_t size_t;
struct nothrow_t {
  explicit nothrow_t() = default;
};
extern const nothrow_t nothrow;
class bad_alloc : public exception {
public:
  ~bad_alloc() noexcept;
  const char *what() const noexcept;
};
} // namespace std
void *operator new(std::size_t, const std::nothrow_t &) noexcept;
void *operator new[](std::size_t, const std::nothrow_t &) noexcept;
void operator delete(void *, const std::nothrow_t &) noexcept;
void operator delete[](void *, const std::nothrow_t &) noexcept;
inline void *operator new(std::size_t, void *p) noexcept { return p; }
inline void *operator new[](std::size_t, void *p) noexcept { return p; }
inline void operator delete(void *, void *) noexcept {}
inline void operator delete[](void *, void *) noexcept {}
namespace std {
class type_info {
public:
  virtual ~type_info();
  const char *name() const noexcept { return __name[0] == '*' ? __name + 1 : __name; }
  bool operator==(const type_info &t) const noexcept;

protected:
  const char *__name;
};
class bad_cast : public exception {
public:
  ~bad_cast() noexcept;
  const char *what() const noexcept;
};
class bad_typeid : public exception {
public:
  ~bad_typeid() noexcept;
  const char *what() const noexcept;
};
} // namespace std
// An object that prints what happens to it and counts how many there are. The
// constructor or copy number fail_at throws.
struct N {
  int id;
  static int live, fail_at, count;
  void next(const char *what) {
    if (++count == fail_at) {
      printf("throw %s %d\n", what, id);
      throw id;
    }
    live++;
    printf("%s%d\n", what, id);
  }
  N(int i = 0) : id(i) { next("+"); }
  N(const N &o) : id(o.id + 100) { next("c"); }
  N(N &&o) : id(o.id + 1000) { next("m"); }
  N &operator=(const N &o) {
    if (++count == fail_at)
      throw id;
    id = o.id;
    return *this;
  }
  ~N() {
    live--;
    printf("-%d\n", id);
  }
};
int N::live, N::fail_at, N::count;
// Runs f with each of the first n steps failing.
void sweep(void (*f)(), int n) {
  for (int i = 0; i <= n; i++) {
    N::count = N::live = 0;
    N::fail_at = i;
    printf("== %d\n", i);
    try {
      f();
    } catch (int e) {
      printf("caught %d\n", e);
    } catch (...) {
      puts("other");
    }
    printf("live %d\n", N::live);
  }
}
