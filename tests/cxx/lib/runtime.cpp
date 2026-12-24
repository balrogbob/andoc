// The ABI runtime as the library sees it: handlers, operator new, exception
// objects' lifetimes across exception_ptr, and terminate.
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <exception>
#include <new>
#include <stdexcept>
#include <thread>
#include <typeinfo>
#include <test.h>

static int handled, alive;

struct Tracked : std::runtime_error {
  Tracked() : std::runtime_error("tracked") { alive++; }
  Tracked(const Tracked& o) : std::runtime_error(o) { alive++; }
  ~Tracked() override { alive--; }
};

static void no_memory() {
  if (++handled == 3)
    std::set_new_handler(nullptr);
}

// AddressSanitizer brings its own operator new, which stops the program when
// memory runs out.
static void allocation() {
#ifndef __SANITIZE_ADDRESS__
  volatile std::size_t huge = SIZE_MAX / 4;
  CHECK(std::get_new_handler() == nullptr);
  CHECK(std::set_new_handler(no_memory) == nullptr);
  CHECK(std::get_new_handler() == no_memory);
  try {
    void* volatile p = ::operator new(huge);
    ::operator delete(p);
  } catch (const std::bad_alloc& e) {
    std::printf("%s after %d\n", e.what(), handled);
  }
  void* volatile p = ::operator new(huge, std::nothrow);
  CHECK(p == nullptr);
  int* q = new (std::nothrow) int[4];
  CHECK(q);
  delete[] q;
#endif
}

static void lifetimes() {
  std::exception_ptr kept;
  try {
    throw Tracked();
  } catch (...) {
    kept = std::current_exception();
  }
  CHECK(alive == 1 && kept);
  std::exception_ptr more = kept;
  kept = nullptr;
  CHECK(alive == 1);
  // Rethrown in another thread, while this one holds it too.
  std::thread([more] {
    try {
      std::rethrow_exception(more);
    } catch (const Tracked& e) {
      std::printf("%s\n", e.what());
    }
  }).join();
  try {
    std::rethrow_exception(more);
  } catch (const std::exception& e) {
    more = nullptr;
    CHECK(alive == 1);
    std::printf("%s %s\n", e.what(), typeid(e) == typeid(Tracked) ? "same" : "other");
  }
  CHECK(alive == 0);
}

static void last_words() {
  std::printf("terminate handler\n");
  std::fflush(stdout);
  std::_Exit(0);
}

int main() {
  allocation();
  lifetimes();
  CHECK(std::set_terminate(last_words) != nullptr);
  CHECK(std::get_terminate() == last_words);
  struct Thrower {
    static void go() noexcept { throw std::logic_error("out of noexcept"); }
  };
  Thrower::go();
}
