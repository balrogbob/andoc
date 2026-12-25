// A function name for a reference to a class or pointer; T x(args...) with an empty pack.
#include <cstdio>
#include <functional>
#include <string>
struct G {
  static void pad(int bits, std::string *s, int *id) { *s += std::to_string(bits + (*id)++); }
  static void none(int, std::string *, int *) {}
  void gen(int f, std::string *s, int *id, const std::function<void(int, std::string *, int *)> &fn) { fn(f, s, id); }
  void run() { std::string s; int id = 3; gen(4, &s, &id, pad); gen(4, &s, &id, G::pad); gen(4, &s, &id, &G::pad); gen(1, &s, &id, none); puts(s.c_str()); std::function<void(int, std::string *, int *)> f = pad; f(1, &s, &id); puts(s.c_str()); }
};
struct P { int a, b; };
template<class T, class... A> T make(A &&...a) { T v(static_cast<A &&>(a)...); return v; }
template<class T, class... A> T make2(A &&...a) { T v{static_cast<A &&>(a)...}; T *w = new T(static_cast<A &&>(a)...); v.a += w->a; return v; }
void t(const std::function<int(int)> &f) { printf("%d\n", f(3)); }
void t2(std::function<int(int)> &&f) { printf("%d\n", f(4)); }
void t3(int (*const &p)(int)) { printf("%d\n", p(5)); }
int tw(int x) { return 2 * x; }
template<class X> int tm(X x) { return x + 1; }
int main() { t(tw); t(&tw); t(tm<int>); t2(tw); t2(tm<int>); t3(tw); t3(tm); G().run(); P p = make<P>(), q = make<P>(P{1, 2}), r = make2<P>(); printf("%d %d %d %d %d %d\n", p.a, p.b, q.a, make<int>(), make<int>(5), r.a); }
