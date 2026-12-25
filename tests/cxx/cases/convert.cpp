// User-defined conversions, references, value categories, ranking.
#include <stdio.h>
struct A { int v; A(int v) : v(v) {} operator int() const { return v; } };
struct B { operator A() const { return A(7); } operator bool() const { return true; } };
struct P { int *p; operator int *() const { return p; } };
struct Fn { typedef int (*F)(int); static int tw(int x) { return 2 * x; } operator F() const { return tw; } };
struct R { int x = 3; operator int &() { return x; } operator const int &() const { return x; } };
struct Q { Q(const char *s) { printf("Q(%s) ", s); } Q(const Q &) { printf("Qc "); } };
struct Any { Any(...) { printf("Any(...) "); } };
void a(A x) { printf("a%d ", x.v); }
void ref(const A &x) { printf("ref%d ", x.v); }
void q(Q) { puts("q"); }
void d(double) { puts("double"); } void d(int) { puts("int"); }
void l(long) { puts("long"); } void l(double) { puts("dbl"); }
void cr(const int &) { puts("const int&"); } void cr(int &&) { puts("int&&"); }
void vol(volatile int &) { puts("vol&"); } void vol(const volatile int &) { puts("cvol&"); }
struct S1 {}; struct S2 { S2(S1) {} }; struct S3 { S3(S1) {} };
void s(S2, int) { puts("S2,int"); } void s(S3, long) { puts("S3,long"); }
struct Base { void f(int) { puts("Base::f(int)"); } void f(double) { puts("Base::f(double)"); } void g() { puts("Base::g"); } };
struct Der : Base { using Base::f; void f(int) { puts("Der::f(int)"); } void g(int) { puts("Der::g(int)"); } };
struct Cmp { int v; friend bool operator==(const Cmp &a, const Cmp &b) { return a.v == b.v; } friend bool operator!=(const Cmp &a, const Cmp &b) { return !(a == b); } friend Cmp operator-(Cmp a) { return {-a.v}; } };
struct Out { Out &operator<<(int i) { printf("%d", i); return *this; } Out &operator<<(const char *s) { printf("%s", s); return *this; } Out &operator<<(Out &(*f)(Out &)) { return f(*this); } Out &operator<<(double d) { printf("%g", d); return *this; } Out &operator<<(char c) { printf("'%c'", c); return *this; } Out &operator<<(const void *p) { printf("ptr"); return *this; } Out &operator<<(bool b) { printf(b ? "true" : "false"); return *this; } };
Out &endl(Out &o) { puts(""); return o; }
Out &operator<<(Out &o, const A &a) { return o << "A{" << a.v << "}"; }
int &pick(int &a, int &b, bool w) { return w ? a : b; }
int count = 0; int bump() { return ++count; }
int main() {
  a(5); a(A(6)); a(B()); ref(8); ref('c'); puts("");
  int i = 4; P p = {&i}; printf("%d %d %d\n", *p, p[0], p == &i); if (p) puts("p"); p.p = nullptr; if (!p) puts("!p");
  printf("%d\n", Fn()(21));
  R r; int &ri = r; ri = 9; r = R(); printf("%d ", r.x); int sum = r + 1; printf("%d %d\n", sum, r * r);
  q("x"); Q qq = "y"; Q q2 = qq; Q q3(qq); puts("");
  Any an(1, 2), an2; puts("");
  d(1.0f); d('c'); l(1L); cr(i); cr(1); const int ci = 1; cr(ci); volatile int vi = 0; vol(vi); vol(i);
  Der de; de.f(1); de.f(1.5); de.g(1); de.Base::g();
  Cmp c1 = {1}, c2 = {2}; printf("%d %d %d\n", c1 == c2, c1 != c2, (-c1).v);
  Out o; A av(3); o << 1 << " " << 2.5 << ' ' << 'x' << " " << av << " " << true << " " << (void *)0 << endl;
  pick(i, count, true) = 50; printf("%d\n", i); (i ? i : count) = 51; printf("%d\n", i);
  int k = 0; k = (bump(), bump()) + (k += 3); printf("%d\n", k);
  (k += 2) *= 3; ++(++k); printf("%d\n", k); int *pk = &(k = 5); (*pk)++; printf("%d\n", k);
  const A &ca = 12; A &&ra = A(13); A x = ra; ra.v = 14; printf("%d %d %d\n", ca.v, x.v, ra.v);
  switch (A(2)) { case 2: puts("switch A"); }
  int arr[4]; printf("%d\n", arr[0] = A(1) + A(2)); 
  bool b = B() ? true : false; double dd = A(3) / 2.0; printf("%d %g\n", b, dd);
  unsigned char uc = 200; uc += 100; short sh = 10; sh <<= 2; printf("%d %d %d\n", uc, sh, uc > -1);
  long long big = 1; big <<= 40; int trunc = big; float f = 0.1f; printf("%lld %d %d\n", big, trunc, f == 0.1);
}
