// flags: -std=c++20
#include <stdio.h>
struct E {
  int e;
  E() { e = 4; }
  explicit E(int k) : e(k) {}
};
struct M {
  int a, b;
  const int c;
  int d[3];
  int *p;
  struct {
    int u, v;
  };
  E e, f{6}, arr[2];
  union {
    int q;
    float w;
  };
  M() : a(1), b{a + 1}, c(b + 1), d{1, 2}, p(), u(8), v(u), e(3), q(77) {}
  M(int k) : M() { a = k; }
};
struct Agg {
  E e;
  int k = 5;
  E g{9};
  const char *s;
};
struct NV {
  int a;
  int b;
};
struct Holder {
  NV n;
  Holder() : n() {}
};
struct Dflt {
  int x;
  Dflt() = default;
  Dflt(int) : x(1) {}
};
struct Mem {
  int i{3};
  int j = i * 2;
  int k{i + j};
  Mem *self = this;
};
int main() {
  M m, n(10);
  printf("%d %d %d %d%d%d %d %d %d %d %d %d %d %d\n", m.a, m.b, m.c, m.d[0], m.d[1], m.d[2], m.p == nullptr,
         m.u, m.v, m.e.e, m.f.e, m.arr[1].e, m.q, n.a);
  Agg a{E(1), 2};
  Agg b = {};
  Agg c{};
  printf("%d %d %d %d %d %d\n", a.e.e, a.k, a.g.e, a.s == nullptr, b.k, c.e.e);
  printf("%d %d %d\n", Holder().n.b, NV().a, Dflt().x);
  Mem k;
  printf("%d %d %d\n", k.j, k.k, k.self == &k);
  int *z = new int();
  printf("%d\n", *z);
  delete z;
  NV *nv = new NV();
  printf("%d\n", nv->b);
  delete nv;
  static NV snv;
  printf("%d\n", snv.a);
  double dd = double();
  int ii = int{};
  printf("%g %d\n", dd, ii);
}
