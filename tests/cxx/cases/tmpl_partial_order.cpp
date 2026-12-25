#include <type_traits>
#include <cstdio>
struct V {};
template <class F> struct rmc {};
template <class C, class R, class... A> struct rmc<R (C::*)(A...)> {
  using type = R(A...);
};
template <class C, class R, class... A> struct rmc<R (C::*)(A...) const> {
  using type = R(A...);
};
template <class F> struct sfo {
  using type = typename rmc<decltype(&F::operator())>::type;
};
template <class Fn, class F = std::remove_reference_t<Fn>>
using sig = std::conditional_t<
    std::is_function<F>::value, F,
    typename std::conditional_t<std::is_pointer<F>::value || std::is_member_pointer<F>::value,
                                std::remove_pointer<F>, sfo<F>>::type>;
template <class C, class A = V (*)(), class = sig<C>, class = sig<A>> struct fac;
template <class F, class R, class... A> struct fac<F, V (*)(), R(A...)> {
  static const int n = 1;
};
template <class C, class A, class R, class... CA, class AR, class... AA>
struct fac<C, A, R(CA...), AR(AA...)> {
  static const int n = 2;
};
template <class F> int f(F) { return fac<F>::n; }
int main() {
  printf("%d %d\n", f([](int x) { return x; }), fac<int (*)(), int (*)(char)>::n);
}
