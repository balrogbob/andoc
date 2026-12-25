// Namespaces, using, argument-dependent lookup, linkage.
#include <stdio.h>
namespace a {
  int x = 1;
  namespace b { int y = 2; int f() { return x + y; } }
  inline namespace v1 { int z = 3; struct T { int n; }; int get(T t) { return t.n; } }
  struct P { int p; friend int hidden(P q) { return q.p * 2; } };
  void show(const P &p) { printf("a::show %d\n", p.p); }
  P operator+(P a, P b) { return P{a.p + b.p}; }
}
namespace a { int again = 4; namespace b { int more() { return again + y; } } }
namespace c = a::b;
namespace { int secret = 5; int hush() { return secret; } struct Loc { int q; int m() { return q; } }; }
namespace d::e { int deep = 6; }
using a::x;
int over(int) { return 1; }
namespace o { int over(double) { return 2; } }
namespace p { using ::over; using o::over; int t() { return over(1) * 10 + over(1.5); } }
extern "C" { int c_fn(int a) { return a + 1; } int c_var = 12; }
extern "C" int c_fn(int);
static int shadow = 100;
struct Outer {
  static int count;
  enum Kind { K1 = 5, K2 };
  struct Inner { int i; int get() const { return i + count; } };
  typedef int Int;
  Int m(Kind k) { return k + shadow; }
};
int Outer::count = 50;
typedef struct { int an; } Anon;
int main() {
  using namespace a::b;
  printf("%d %d %d %d\n", y, f(), c::f(), more());
  printf("%d %d %d\n", a::z, a::v1::z, get(a::T{8}));
  a::P p = {3};
  show(p + p);
  printf("%d %d %d\n", hidden(p), hush(), d::e::deep);
  Loc l = {7};
  printf("%d %d %d\n", l.m(), x, p::t());
  printf("%d %d\n", c_fn(c_var), ::shadow);
  int shadow = 1;
  { int shadow = 2; printf("%d %d\n", shadow, ::shadow); }
  Outer::Inner in = {4};
  Outer out;
  printf("%d %d %d\n", in.get(), out.m(Outer::K2), out.K1 + shadow);
  Anon an = {9};
  printf("%d\n", an.an);
  struct Local { int v; static int twice(int a) { return a * 2; } int f() { return twice(v); } } lo = {21};
  printf("%d\n", lo.f());
  { using a::again; again++; printf("%d\n", a::again); }
  extern int later;
  printf("%d\n", later);
}
int later = 99;
