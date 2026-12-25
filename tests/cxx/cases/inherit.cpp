// flags: -std=c++20
#include <stdio.h>
struct A {
  int a;
  A(int a = 1) : a(a) { printf("A%d ", a); }
  A(const char *) : a(50) {}
  virtual ~A() { printf("~A "); }
  virtual int f(int x) { return a + x; }
  int g() { return 1; }
};
struct B : A {
  using A::A;
  int b = 2;
  int f(int x) override { return A::f(x) * 2; }
  int g(int) { return 2; }
  using A::g;
};
struct C final : private B {
  C() : B(7) {}
  using B::a;
  using B::f;
  operator const B &() const { return *this; }
};
struct V {
  int v;
  V(int v) : v(v) { printf("V%d ", v); }
};
struct L : virtual V {
  L() : V(1) {}
};
struct R : virtual V {
  R() : V(2) {}
};
struct D : L, R {
  D() : V(3) {}
  D(int x) : V(x), R() {}
  int sum() { return v + L::v + R::v; }
};
int main() {
  B b(5), c, d("x");
  A &r = b;
  printf("%d %d %d %d %d\n", r.f(1), b.g(), b.g(1), c.a, d.a);
  C e;
  printf("%d %d\n", e.f(2), e.a);
  D dd, d2(9);
  printf("%d %d\n", dd.sum(), d2.v);
  L l;
  R rr;
  puts("");
  B copy = b;
  copy.a = 9;
  b = copy;
  printf("%d\n", b.a);
  A sl = b;
  printf("%d\n", sl.f(0));
}
