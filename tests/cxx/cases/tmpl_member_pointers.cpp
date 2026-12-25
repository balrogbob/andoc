#include <cstdio>
#include <functional>
template <class R, class C, class... A> struct mf {
  C *c;
  R (C::*f)(A...);
  R operator()(A... a) { return (c->*f)(a...); }
};
template <class R, class C, class... A> mf<R, C, A...> bind_(C *c, R (C::*f)(A...)) { return {c, f}; }
template <class R, class C, class... A> int kind(R (C::*)(A...) const) { return 1; }
template <class R, class C, class... A> int kind(R (C::*)(A...)) { return 2; }
template <class R, class C, class... A> int kind(R (C::*)(A...) const noexcept) { return 3; }
template <class R, class C> int kind(R C::*) { return 4; }
struct S {
  int v;
  int add(int a, int b) { return v + a + b; }
  int c() const { return v; }
  void n() const noexcept {}
};
int main() {
  S s{1};
  printf("%d %d%d%d%d\n", bind_(&s, &S::add)(2, 3), kind(&S::add), kind(&S::c), kind(&S::n), kind(&S::v));
  printf("%d\n", std::mem_fn(&S::add)(s, 1, 1));
}
