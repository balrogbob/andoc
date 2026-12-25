// Specializations that both files have, or that one of them instantiates.
extern "C" int printf(const char *, ...);
template<class T> struct Count { static int n; static inline T last = T(); int id = ++n; Count(T t) { last = t; } virtual ~Count() { --n; } virtual int f() { static int calls; return ++calls * 100 + id; } };
template<class T> int Count<T>::n = sizeof(T);
template<class T> inline int shared = 7; template<class T> T next(T t) { static T sum = t; return sum += t; }
template<class T, int N = 3> struct Ext { T v[N]; T total() const; template<class U> U as() const { return U(total()); } static int made; struct In { T t; int g(); }; };
template<class T, int N> T Ext<T, N>::total() const { T s{}; for (T x : v) s += x; return s; } template<class T, int N> int Ext<T, N>::made = N; template<class T, int N> int Ext<T, N>::In::g() { return t + N; }
extern template struct Ext<int>; extern template double next(double);
template<class... T> auto pack(T... t) { return [=](auto f) { return (f(t) + ... + 0); }; }
template<class T> auto dt(const T &t) -> decltype(t.x + 1) { return t.x + 1; } template<class T, class = void> struct Is { static const int v = 0; }; template<class T> struct Is<T, decltype(void(T().x))> { static const int v = 1; };
struct P { int x; }; template<template<class> class C, class T> int tt(C<T> &c) { return c.f(); }
int other(Count<int> *, P); int calls(); void thrower(int);
struct Err { int c; }; template<class T> struct TErr : Err { T t; };
#if PART == 1
template struct Ext<int>; template double next(double);
int other(Count<int> *c, P p) { Count<int> local(9); return c->f() + tt(local) + dt(p) + Is<P>::v + shared<int>++; }
int calls() { return next(5) + pack(1, 2.5, 'a')([](auto x) { return int(x); }); }
void thrower(int k) { if (k) throw TErr<char>{{k}, 'z'}; throw TErr<int>{{k}, 4}; }
#else
int main() {
  Count<int> a(1), b(2); Ext<int> e{{1, 2, 3}}; Ext<int>::In in{4};
  int r = other(&b, P{3}); printf("%d %d %d\n", r, Count<int>::n, Count<int>::last);
  r = other(&a, P{4}); int q = tt(a); printf("%d %d %d %d\n", r, q, shared<int>, dynamic_cast<Count<int> *>(&a) == &a);
  r = calls(); q = next(5); printf("%d %d %d\n", r, q, next(5)); printf("%g %d %g %d %d\n", next(1.5), e.total(), e.as<double>(), e.made, in.g());
  printf("%d\n", pack(3, 4)([](auto x) { return x * 2; }));
  for (int i = 0; i < 2; i++) try { thrower(i); } catch (TErr<char> &x) { printf("char %d %c\n", x.c, x.t); } catch (Err &x) { printf("err %d\n", x.c); }
}
#endif
