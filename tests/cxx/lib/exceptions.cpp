// <exception>, <stdexcept>, <typeinfo> and <new>.
#include <exception>
#include <new>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <test.h>

struct Mine : std::runtime_error {
  using std::runtime_error::runtime_error;
};
struct Base { virtual ~Base() {} };
struct Derived : Base {};
struct alignas(64) Wide { char c; };

static void show(std::exception_ptr p) {
  try {
    std::rethrow_exception(p);
  } catch (const std::exception& e) {
    std::printf("what: %s\n", e.what());
    try {
      std::rethrow_if_nested(e);
    } catch (...) {
      std::printf("  nested in it:\n");
      show(std::current_exception());
    }
  } catch (int i) {
    std::printf("int %d\n", i);
  }
}

int main() {
  try {
    throw std::out_of_range(std::string("index ") + "7");
  } catch (const std::logic_error& e) {
    std::printf("%s\n", e.what());
  }
  Mine m("mine");
  Mine copy = m;
  std::runtime_error other("other");
  other = copy;
  CHECK(std::string(other.what()) == "mine");
  CHECK_THROWS(throw std::invalid_argument("a"), std::logic_error);
  CHECK_THROWS(throw std::length_error("a"), std::logic_error);
  CHECK_THROWS(throw std::domain_error("a"), std::logic_error);
  CHECK_THROWS(throw std::range_error("a"), std::runtime_error);
  CHECK_THROWS(throw std::overflow_error("a"), std::runtime_error);
  CHECK_THROWS(throw std::underflow_error("a"), std::exception);

  std::exception_ptr none;
  CHECK(!none && none == nullptr && !std::current_exception());
  std::exception_ptr p = std::make_exception_ptr(Mine("kept"));
  std::exception_ptr p2 = p;
  CHECK(p && p2 == p);
  p = nullptr;
  show(p2);
  p = std::move(p2);
  std::swap(p, p2);
  show(p2);
  try {
    throw 5;
  } catch (...) {
    p = std::current_exception();
  }
  show(p);
  try {
    try {
      throw std::runtime_error("inner");
    } catch (...) {
      std::throw_with_nested(std::logic_error("outer"));
    }
  } catch (...) {
    show(std::current_exception());
  }

  struct Probe {
    ~Probe() { std::printf("uncaught %d\n", std::uncaught_exceptions()); }
  };
  try {
    Probe probe;
    throw 1;
  } catch (int) {
    std::printf("uncaught %d\n", std::uncaught_exceptions());
  }

  Base b;
  CHECK_THROWS(dynamic_cast<Derived&>(b), std::bad_cast);
  Derived d;
  Base& r = d;
  CHECK(typeid(r) == typeid(Derived) && typeid(r) != typeid(Base));
  CHECK(typeid(r).hash_code() == typeid(Derived).hash_code());
  CHECK(typeid(int).before(typeid(char)) != typeid(char).before(typeid(int)));

  Wide* w = new Wide[2];
  CHECK(reinterpret_cast<std::size_t>(w) % 64 == 0);
  delete[] w;
  int* n = new (std::nothrow) int(3);
  CHECK(n && *n == 3);
  delete n;
  alignas(int) unsigned char buf[sizeof(int)];
  int* placed = new (buf) int(4);
  CHECK(*std::launder(placed) == 4);
  std::bad_alloc ba;
  std::printf("%d\n", ba.what() != nullptr);
}
