#include <stdio.h>
template <class A, class B> struct Pair {
  A a;
  B b;
  Pair(A x, B y) : a(x), b(y) {}
};
template <class T> struct Vec {
  typedef T value_type;
  typedef const value_type &cref;
  int n;
  Vec(int c, cref v) : n(c * sizeof(T)) {}
  template <class It> Vec(It a, It b, int = 0) : n(b - a) {}
  Vec() : n(-1) {}
};
template <class It> Vec(It *, It *) -> Vec<char>;
template <class T> struct Agg {
  T x;
};
template <class T> Agg(T) -> Agg<T>;
template <class T = int> struct Df {
  T t = 5;
};
template <class T> struct Wr {
  T t;
  explicit Wr(T x) : t(x) {}
};
template <class T> struct Fw {
  T t;
  template <class U> Fw(U &&u, T v) : t(v) {}
};
int main() {
  Pair p(1, 2.5);
  printf("%d %g %zu\n", p.a, p.b, sizeof p);
  Vec v(3, 'c');
  Vec w(4, 2.0f);
  printf("%d %d\n", v.n, w.n);
  int a[4];
  Vec z(a, a + 4);
  printf("%d %zu\n", z.n, sizeof z);
  Agg g{3.5};
  printf("%g\n", g.x);
  Df d;
  printf("%d\n", d.t);
  auto q = Pair(1L, 'x');
  printf("%zu\n", sizeof q);
  Pair c = p;
  printf("%g\n", c.b);
  Wr r(3);
  Wr r2{r};
  printf("%d\n", r2.t);
  Fw f(1, 2.0);
  printf("%g\n", f.t);
  printf("%d\n", Pair{3, 4}.b);
}
