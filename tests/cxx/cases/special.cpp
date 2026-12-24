// Special members: implicit, defaulted, deleted, inherited, delegating.
#include <stdio.h>
struct T { int n; T(int n = 0) : n(n) { printf("T%d ", n); } T(const T &o) : n(o.n) { printf("Tc%d ", n); } T(T &&o) : n(o.n) { o.n = -1; printf("Tm%d ", n); }
  T &operator=(const T &o) { n = o.n; printf("T=%d ", n); return *this; } T &operator=(T &&o) { n = o.n; printf("T=m%d ", n); return *this; } ~T() { printf("~T%d ", n); } };
struct Implicit { T a{1}, b{2}; int k = 3; T arr[2] = {4, 5}; };
struct Def { T t; Def() = default; Def(const Def &) = default; Def &operator=(const Def &) = default; ~Def() = default; Def(int x) : t(x) {} };
struct OutDef { T t; OutDef(); OutDef(const OutDef &); ~OutDef(); };
OutDef::OutDef() = default;
OutDef::OutDef(const OutDef &) = default;
OutDef::~OutDef() = default;
struct MoveOnly { T t; MoveOnly(int i) : t(i) {} MoveOnly(MoveOnly &&) = default; MoveOnly &operator=(MoveOnly &&) = default; };
struct Deriv : Implicit { T last{9}; };
struct A { A(int a, const char *s, double d = 1.5) { printf("A(%d,%s,%g) ", a, s, d); } A(T t) { printf("A(T%d) ", t.n); } explicit A(T *p) { printf("A(T*) "); } };
struct B : A { using A::A; T m{6}; B(char) : A(1, "char") {} };
struct Del { Del(int i) : Del(i, 2) { printf("Del(1) "); } Del(int a, int b) : v(a + b) { printf("Del(2) "); } int v; T t; ~Del() { printf("~Del "); } };
struct VB { int v; VB(int v = 0) : v(v) { printf("VB%d ", v); } VB(const VB &o) : v(o.v) { printf("VBc "); } VB &operator=(const VB &o) { v = o.v; printf("VB= "); return *this; } };
struct M1 : virtual VB { T t{11}; M1() : VB(1) {} };
struct M2 : virtual VB { T t{12}; M2() : VB(2) {} };
struct Dia : M1, M2 { T t{13}; Dia() : VB(3) {} };
struct Pod { int a[4]; char c; };
struct WithRef { int &r; int v; };
struct Conv { T t; operator T() const & { printf("op& "); return t; } operator T() && { printf("op&& "); return static_cast<T &&>(t); } };
MoveOnly mk(int i) { MoveOnly m(i); return m; }
MoveOnly mk2(MoveOnly m) { return m; }
int main() {
  { Implicit i; puts(""); Implicit j = i; puts(""); j = i; puts(""); Implicit k = static_cast<Implicit &&>(i); puts(""); k = static_cast<Implicit &&>(j); puts(""); } puts("");
  { Def d, e(d); e = d; Def f(7); d = Def(8); } puts("");
  { OutDef d, e = d; } puts("");
  { MoveOnly m(20); MoveOnly n = static_cast<MoveOnly &&>(m); n = mk(21); MoveOnly o = mk2(mk(22)); } puts("");
  { Deriv d; Deriv e(d); e = d; } puts("");
  { B b(1, "x"), c(2, "y", 2.5), d(T(5)), e('c'), f((T *)nullptr); } puts("");
  { Del d(5); printf("v%d ", d.v); } puts("");
  { Dia d; puts(""); Dia e = d; puts(""); e = d; puts(""); } puts("");
  { Pod p = {{1, 2, 3}, 'c'}; Pod q; q = p; Pod r(q); printf("%d %c %d", r.a[2], r.c, r.a[3]); } puts("");
  { int i = 4; WithRef w = {i, 5}, x = w; x.r = 6; printf("%d %d", i, w.v); } puts("");
  { Conv c = {T(30)}; T a = c; T b = static_cast<Conv &&>(c); T d(c); } puts("");
}
