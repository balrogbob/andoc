#include <stdio.h>
struct A {
  A(int) {}
  A(double) {}
};
struct S {
  int f() & { return 1; }
  int f() && { return 2; }
  int f() const & { return 3; }
  int g(int) { return 1; }
  int g(int) const { return 2; }
};
int f(int, ...) { return 1; }
int f(int, int) { return 2; }
int f(const char *) { return 3; }
int f(void *) { return 4; }
int f(bool) { return 5; }
int r(int &) { return 1; }
int r(const int &) { return 2; }
int r(int &&) { return 3; }
int p(const void *) { return 1; }
int p(const int *) { return 2; }
int p(...) { return 3; }
int e(unsigned) { return 1; }
int e(unsigned long) { return 2; }
int e(short) { return 3; }
int e(float) { return 4; }
int ar(int (&)[3]) { return 3; }
int ar(int (&)[4]) { return 4; }
int ar(int *, int = 0) { return 0; }
int np(decltype(nullptr)) { return 1; }
int np(int *) { return 2; }
int cl(const A &, int) { return 1; }
int cl(A, long) { return 2; }
int fn(int (*)(int)) { return 1; }
int fn(int (*)(double)) { return 2; }
int h1(int);
int h1(double);
int one(double) { return 0; }
int h1(int x) { return x; }
int h1(double) { return -1; }
int ll(long long) { return 1; }
int ll(unsigned long long) { return 2; }
int main() {
  int i = 0;
  const int ci = 0;
  S s;
  const S cs;
  printf("%d%d%d%d%d\n", f(1), f(1, 2), f("s"), f(&i), f(true));
  printf("%d%d%d%d\n", r(i), r(ci), r(1), r(static_cast<int &&>(i)));
  printf("%d%d%d\n", p(&i), p("s"), p(1.5));
  printf("%d%d%d%d\n", s.f(), S().f(), cs.f(), s.g(1) * 10 + cs.g(1));
  printf("%d%d%d%d\n", e(1u), e(1ul), e(1.0f), e((short)1));
  int a3[3], a4[4];
  printf("%d%d%d%d\n", 0, 0, np(nullptr), np(&i));
  printf("%d%d\n", cl(1, 2), cl(1, 2L));
  printf("%d\n", fn(one));
  int (*fp)(double) = h1;
  printf("%d %d %d%d\n", fp(1), h1(4), ll(1LL), ll(1ULL));
}
