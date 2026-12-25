#include <stdio.h>
typedef int (*Fn)(int);
int inc(int x) { return x + 1; }
int dbl(int x) { return x * 2; }
int two(const struct Ops &o, int k);
struct Ops {
  const char *name;
  Fn f;
  int (*g)(const Ops &, int);
} ops[] = {{"inc", inc, two}, {"dbl", &dbl, two}};
int two(const Ops &o, int k) { return o.f(o.f(k)); }
struct Cb {
  Fn f;
  int operator()(int x) const { return f(x); }
};
int run(Fn f, int n) { return f(n); }
int run(const Cb &c, int n) { return -c(n); }
Fn choose(bool b) { return b ? inc : dbl; }
int (*const table[2])(int) = {inc, dbl};
extern "C" typedef void (*CF)(void);
struct S {
  static int st(int x) { return x - 1; }
  Fn m = st;
  int call(int x) { return m(x) + (*m)(x) + (this->m)(x); }
};
int main() {
  for (const Ops &o : ops)
    printf("%s %d %d\n", o.name, o.f(5), o.g(o, 5));
  printf("%d %d %d %d\n", run(inc, 1), run(Cb{dbl}, 3), choose(false)(9), table[1](4));
  S s;
  printf("%d %d\n", s.call(3), S().m(1));
  Fn f = nullptr;
  if (!f)
    f = &S::st;
  printf("%d %d\n", (*f)(8), (**f)(8));
}
