// Generic closures convert to pointers to functions.
#include <cstdio>
struct M { int k; };
int call(int (*p)(M &, bool), M &m) { return p(m, true); }
int over(int (*p)(int)) { return p(3); }
int over(char *(*p)(char *)) { static char s[] = "xyz"; return p(s)[0]; }
template<class T> inline T twice(T v) {
  T (*p)(T) = [](auto x) { return x + x; };
  return p(v);
}
struct Holder {
  void (*f)(M &, int);
  Holder &operator=(void (*g)(M &, int)) { f = g; return *this; }
};
int main() {
  M m{4};
  printf("%d\n", call([](auto &x, bool b) { return x.k + b; }, m));
  printf("%d\n", over([](auto x) -> int { return x * 2; }));
  printf("%d %g\n", twice(3), twice(1.25));
  auto l = [](auto x, auto... r) { return x + (0 + ... + r); };
  int (*a)(int, int) = l;
  double (*b)(double) = l;
  int (*c)(int, int) = l;
  printf("%d %g %d\n", a(1, 2), b(1.5), a == c);
  Holder h;
  h = [](auto &x, int n) { x.k += n; };
  h.f(m, 5);
  printf("%d\n", m.k);
}
