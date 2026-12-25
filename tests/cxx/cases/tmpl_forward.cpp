#include <stdio.h>
template <class T> struct rr {
  typedef T type;
};
template <class T> struct rr<T &> {
  typedef T type;
};
template <class T> struct rr<T &&> {
  typedef T type;
};
template <class T> constexpr T &&fwd(typename rr<T>::type &t) { return static_cast<T &&>(t); }
template <class T> constexpr typename rr<T>::type &&mv(T &&t) {
  return static_cast<typename rr<T>::type &&>(t);
}
struct M {
  M() {}
  M(const M &) { puts("copy"); }
  M(M &&) { puts("move"); }
};
void sink(M) {}
void cat(M &) { puts("&"); }
void cat(const M &) { puts("const&"); }
void cat(M &&) { puts("&&"); }
template <class T> void pass(T &&t) { cat(fwd<T>(t)); }
template <class F, class... A> decltype(auto) call(F &&f, A &&...a) { return fwd<F>(f)(fwd<A>(a)...); }
int &ref(int &x) { return x; }
int add(int a, int b) { return a + b; }
int main() {
  M m;
  const M c;
  pass(m);
  pass(c);
  pass(M());
  call(sink, m);
  call(sink, mv(m));
  int x = 1;
  call(ref, x) = 9;
  printf("%d %d\n", x, call(add, 3, 4));
  void (*p)(M &&) = pass;
  p(M());
}
