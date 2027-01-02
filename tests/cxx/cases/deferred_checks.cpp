// What counts only when it is used: noexcept with this, arguments of ... that are not
// evaluated, lists in a list for auto, members named through a using declaration, operators for a class
// that is not defined, casts to private bases.
// flags: -std=c++20
#include <stdio.h>
#include <iterator>
#include <string>
#include <utility>
#include <initializer_list>
#include <iosfwd>
#include <string_view>

namespace noexcept_this {
struct P { int* operator->(); };
template<class T> constexpr T* helper(T& t) noexcept { return &t; }
template<class S> concept ND = requires(const S& s) { { s.deref() } noexcept; };
template<class S> struct Facade {
  using self = S;
  constexpr decltype(auto) operator*() const noexcept(ND<S>) { return static_cast<const S&>(*this).deref(); }
  constexpr decltype(auto) operator->() const noexcept((ND<S> && noexcept(helper(**this)))) { return helper(**this); }
  decltype(auto) get() const noexcept(noexcept(**this)) { return **this; }
};
struct It : Facade<It> { int* p; int& deref() const noexcept { return *p; } };
static_assert(noexcept(std::declval<It>().operator->()) && noexcept(std::declval<It>().get()));
static_assert(requires(It i) { i.operator->(); });
int run() { int x = 4; It i; i.p = &x; return *i.operator->() != 4; }
}

namespace variadic {
struct T { static std::true_type f(const int&); static std::false_type f(...); };
template<class D> constexpr bool v = decltype(T::f(std::declval<D>()))::value;
static_assert(!v<std::string> && v<int>);
int run() { return 0; }
}

namespace nested_lists {
int run() { unsigned long i = 1, j = 2; const auto c = {std::pair{i, j}, {i, 3ul}, {4ul, j}}; return c.size() == 3 && c.begin()[1].second == 3 ? 0 : 1; }
}

namespace using_access {
class B { protected: int g(int); static int s(const B&); template<class T> int t(T) { return 2; } };
int B::g(int x) { return x; } int B::s(const B&) { return 3; }
struct P : B { using B::g; using B::s; using B::t; };
int run() { P p; auto f = &P::g; int (*h)(const B&) = &P::s; auto k = &P::s; return (p.*(int (P::*)(int))f)(2) + h(p) + k(p) - 8; }
}

namespace incomplete_operand {
enum class K { a }; struct logic_t { friend std::ostream& operator<<(std::ostream& os, const logic_t& rhs); };
inline std::string_view toString(K) { return "a"; }
inline std::ostream& operator<<(std::ostream& os, K k) { return os << toString(k); }
int run() { return 0; }
}

namespace private_base {
struct B { int b = 3; }; struct D : private B { int d; };
struct V : private virtual B {};
int run() { D d; V v; B& b = (B&)d; D* q = (D*)&b; return ((B*)&d)->b - 3 + (q != &d) + ((B&)v).b - 3 + (((const B&)d).b - 3); }
}

int main() {
  printf("noexcept_this %d\n", noexcept_this::run());
  printf("variadic %d\n", variadic::run());
  printf("nested_lists %d\n", nested_lists::run());
  printf("using_access %d\n", using_access::run());
  printf("incomplete_operand %d\n", incomplete_operand::run());
  printf("private_base %d\n", private_base::run());
}
