#include <type_traits>
#include <functional>
struct A {
  int f() && { return 1; }
  int g() & { return 2; }
  int h() const & { return 3; }
  int k() const && { return 4; }
};
template <class F, class O, class = void> struct can : std::false_type {};
template <class F, class O>
struct can<F, O, std::void_t<decltype((std::declval<O>().*std::declval<F>())())>> : std::true_type {};
using R = int (A::*)() &&;
using L = int (A::*)() &;
using C = int (A::*)() const &;
using K = int (A::*)() const &&;
static_assert(!can<R, A &>::value && can<R, A>::value && can<L, A &>::value && !can<L, A>::value &&
              can<C, A &>::value && !can<K, A &>::value && can<K, A>::value && !can<R, const A>::value);
static_assert(!std::is_invocable<R, A &>::value && std::is_invocable<R, A>::value &&
              std::is_invocable<L, A &>::value && !std::is_invocable<L, A>::value);
int main() {
  A a;
  R r = &A::f;
  return std::invoke(r, A()) + std::invoke(&A::g, a) + (a.*&A::h)() + (A().*&A::k)() - 10;
}
