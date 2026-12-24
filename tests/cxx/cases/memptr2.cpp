// flags: -std=c++20
#include <stdio.h>
struct A {
  int x = 1, y = 2;
  int f(int a) { return a + x; }
  int g(int a) const { return a * y; }
  virtual int v(int a) { return a; }
  static int s;
  int arr[2] = {5, 6};
};
struct Z {
  int z = 0;
  virtual int zz() { return 77; }
};
struct B : Z, A {
  int w = 3;
  int v(int a) override { return -a; }
};
typedef int (A::*PF)(int);
int apply(A &a, PF f, int v) { return (a.*f)(v); }
int A::*pick(bool b) { return b ? &A::x : &A::y; }
int main() {
  A a;
  B b;
  PF p = &A::f;
  int (A::*cp)(int) const = &A::g;
  int A::*d = &A::y;
  printf("%d %d %d %d\n", (a.*p)(1), (a.*cp)(4), a.*d, apply(b, &A::v, 5));
  int (B::*bp)(int) = &A::f;
  int B::*bd = &A::x;
  printf("%d %d\n", (b.*bp)(1), b.*bd);
  B *q = &b;
  (q->*bd) = 9;
  printf("%d %d\n", b.x, q->*pick(true));
  PF np = nullptr;
  printf("%d %d %d\n", np == nullptr, p != np, p == &A::f);
  PF tab[] = {&A::f, &A::v};
  for (PF f : tab)
    printf("%d ", (a.*f)(3));
  PF back = static_cast<PF>(bp);
  printf("%d\n", (a.*back)(1));
  int(A::*ar)[2] = &A::arr;
  printf("%d\n", (a.*ar)[1]);
  if (d)
    puts("d");
  struct H {
    PF f;
  } h = {&A::f};
  printf("%d\n", (a.*h.f)(10));
  int (Z::*zp)() = &Z::zz;
  printf("%d %zu %zu\n", (q->*zp)(), sizeof p, sizeof d);
}
