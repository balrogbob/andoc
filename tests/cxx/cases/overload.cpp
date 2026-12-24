// Overload resolution.
#include <stdio.h>
void f(int) { puts("int"); }
void f(long) { puts("long"); }
void f(double) { puts("double"); }
void f(char) { puts("char"); }
void f(const char *) { puts("const char*"); }
void f(bool) { puts("bool"); }
void f(void *) { puts("void*"); }
void f(...) { puts("..."); }
void g(int &) { puts("int&"); }
void g(const int &) { puts("const int&"); }
void g(int &&) { puts("int&&"); }
struct S { operator int() const { return 1; } };
struct T { T(int) {} };
void h(S) { puts("S"); }
void h(T) { puts("T"); }
void h(double, int = 2) { puts("double,int"); }
struct B {};
struct D : B {};
struct E : D {};
void k(B *) { puts("B*"); }
void k(D *) { puts("D*"); }
void k(const void *) { puts("cv*"); }
void m(const B &) { puts("const B&"); }
void m(D &) { puts("D&"); }
void p(int *) { puts("int*"); }
void p(const int *) { puts("const int*"); }
void u(unsigned) { puts("unsigned"); }
void u(unsigned long long) { puts("ull"); }
void u(int) { puts("i"); }
void a(int (&)[3]) { puts("[3]"); }
void a(int *) { puts("ptr"); }
void fp(int (*)(int)) { puts("fp int"); }
void fp(double (*)(double)) { puts("fp double"); }
int id(int x) { return x; }
double sq(double x) { return x * x; }
char sq(char x) { return x; }
enum Color { Red };
enum class Mode { On };
void e(int) { puts("e int"); }
void e(Mode) { puts("e Mode"); }
struct Num {
  int v;
  Num(int v) : v(v) {}
  Num operator+(const Num &o) const { return Num(v + o.v); }
  Num &operator++() { ++v; return *this; }
  Num operator++(int) { Num t = *this; v++; return t; }
  int operator()(int a, int b = 4) const { return v * a + b; }
  Num operator-() const { return Num(-v); }
  int *operator->() { return &v; }
  int &operator*() { return v; }
};
Num operator*(const Num &a, const Num &b) { return a.v * b.v; }
bool operator<(const Num &a, const Num &b) { return a.v < b.v; }
struct Ptr { Num *n; Num *operator->() const { return n; } };
struct Q { void f() & { puts("&"); } void f() && { puts("&&"); } void f() const & { puts("const&"); } };
int main() {
  f(1); f(1L); f(1.0f); f('a'); f("s"); f(true); f((void *)0); f(S()); short s = 1; f(s);
  f(Red);
  int i = 1;
  const int ci = 2;
  g(i); g(ci); g(3); g(i + 1); g(static_cast<int &&>(i));
  h(S()); h(3);
  E ee;
  k(&ee); m(ee); const D cd = D(); m(cd); m(B());
  p(&i); p(&ci);
  u(1u); u(1ull); u(Red);
  int arr[3];
  a(&i);
  fp(id);
  double (*pd)(double) = sq;
  printf("%g\n", pd(3));
  fp(sq);
  e(Mode::On); e(Red);
  Num x = 3;
  Num y = x + 4;
  y = 5 * y;
  printf("%d %d\n", y.v, (x++).v);
  printf("%d\n", (++x).v);
  printf("%d %d\n", x(2), (-x)(1, 1));
  printf("%d %d\n", x < y, *x);
  Ptr pp = {&x};
  pp->v = 9;
  printf("%d\n", x.v);
  Q q; q.f(); Q().f(); const Q cq = Q(); cq.f();
  int (*c)(int) = &id;
  printf("%d %d\n", c(5), (*c)(6));
}
