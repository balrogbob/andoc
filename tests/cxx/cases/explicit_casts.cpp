// T(e) is (T)e, explicit conversion functions count in T(e) and T{e}, also one
// whose type is deduced, and lookup through arguments ends for classes that
// name each other.
#include <stdio.h>
typedef __SIZE_TYPE__ U;
typedef void *P;
typedef char &C;
struct B { int b; };
struct D : private B { int d; D() : d(2) { b = 1; } };
typedef B &BR;

struct Cx { double r; Cx(double r) : r(r) {} Cx(const Cx &) = default; };
struct W { explicit operator auto() const { return Cx{2}; } };
struct Y { explicit operator Cx() const { return Cx{3}; } operator const char *() const { return ""; } };

template<class T> struct Base { friend int hidden(const Base &) { return sizeof(T); } };
struct Der : Base<Der> { char c[3]; };
template<class T, class U> struct Both : T, U {};
template<class T> struct Loop : Both<Base<Loop<T>>, Base<T>> {};
int near(Loop<Der>) { return 5; }

template<class T, int N> struct Arr { T v[N]; };
struct E1 { int x; };
struct E2 { int x; };
int pick(const Arr<E1, 2> &) { return 1; }
int pick(const Arr<E2, 2> &) { return 2; }
struct In { const char *s; char t[4]; int v; };
struct Out { In n; int z; };
int flat(Out) { return 3; }
int flat(Cx) { return 4; }

int main() {
  int n = 7;
  void *p = &n;
  const int *cp = &n;
  U u = U(p);
  printf("%d %d %d\n", *(int *)P(u), int(U(p) % sizeof n), P(cp) == p);
  (C(n)) = 'a';
  D d;
  printf("%c %d\n", n & 255, BR(d).b);
  printf("%g %g %g %g\n", Cx(W()).r, Cx{W()}.r, Cx(Y()).r, Cx{Y()}.r);
  printf("%d %d\n", hidden(Der()), near(Loop<Der>()));
  printf("%d %d %d\n", pick({E1{1}, E1{2}}), pick({E2{1}, E2{2}}), flat({"a", "bc", 1, 2}));
}
