// Pointers to members.
#include <stdio.h>
struct A { int a = 1; int f(int x) { return a + x; } int cf() const { return a * 100; } virtual int v() { return 10; } static int s(int x) { return x; } };
struct Pad { int pad = 5; virtual int p() { return pad; } int q() { return pad + 1; } };
struct B : Pad, A { int b = 2; int g(int x) { return b * x; } int v() override { return 20 + b; } virtual int w() { return 30; } };
typedef int (A::*AF)(int);
using AV = int (A::*)();
struct Holder { AF fn; int A::*data; AV v[2]; };
static int A::*gd = &A::a;
static AF gf = &A::f;
static int (B::*gv)() = &B::w;
int apply(A &a, AF f, int x) { return (a.*f)(x); }
int call(const A &a, int (A::*f)() const) { return (a.*f)(); }
int main() {
  A a; B b;
  int A::*pa = &A::a;
  int B::*pb = pa;
  int B::*pb2 = &B::b, B::*nul = nullptr;
  b.a = 7;
  printf("%d %d %d %d\n", a.*pa, b.*pb, b.*pb2, (&b)->*pb);
  b.*pb = 8; (&a)->*pa += 5;
  printf("%d %d %d %d\n", b.a, a.a, nul == nullptr, pb != nullptr);
  AF f = &A::f;
  AV v = &A::v;
  int (B::*bf)(int) = f, (B::*bg)(int) = &B::g;
  int (B::*bv)() = v, (B::*bq)() = &Pad::q;
  printf("%d %d %d %d\n", (a.*f)(1), (b.*bf)(1), (b.*bg)(3), (b.*bv)());
  printf("%d %d %d\n", (a.*v)(), (static_cast<A &>(b).*v)(), (b.*bq)());
  printf("%d %d %d\n", apply(a, &A::f, 3), call(a, &A::cf), (b.*gv)());
  AF n = nullptr;
  printf("%d %d %d %d\n", n == nullptr, f == gf, !n, f ? 1 : 0);
  Holder h = {&A::f, &A::a, {&A::v}};
  printf("%d %d %d %d\n", (a.*h.fn)(2), a.*h.data, (a.*h.v[0])(), h.v[1] == 0);
  Holder z = {};
  printf("%d %d\n", z.data == nullptr, z.fn == nullptr);
  printf("%d %d %zu %zu\n", a.*gd, (a.*gf)(4), sizeof pa, sizeof f);
  int (*sf)(int) = &A::s;
  int (*sf2)(int) = A::s;
  printf("%d %d\n", sf(5), sf2(6));
  int (A::*back)() = static_cast<int (A::*)()>(bv);
  printf("%d\n", (a.*back)());
  int A::*arr[3] = {pa};
  printf("%d %d\n", arr[0] == pa, arr[1] == nullptr);
  A *pp = &b;
  int (A::*sel)() = a.a > 100 ? v : &A::v;
  printf("%d\n", (pp->*sel)());
}
