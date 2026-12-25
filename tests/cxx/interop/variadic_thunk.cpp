// Variadic virtual functions that are called through a second base.
#include <stdarg.h>
extern "C" int printf(const char *, ...);
struct Big { long a[4]; ~Big() {} };
struct A { long pad = 1; virtual int sum(int n, ...) = 0; virtual Big big(int n, ...) = 0; };
struct B { long x = 2; virtual int sum(int n, ...) = 0; virtual Big big(int n, ...) = 0; virtual double d(const char *f, ...) = 0; };
struct C : A, B { int k; C(int k) : k(k) {} int sum(int n, ...) override; Big big(int n, ...) override; double d(const char *f, ...) override { va_list ap; va_start(ap, f); double r = k; for (; *f; f++) r += *f == 'd' ? va_arg(ap, double) : va_arg(ap, int); va_end(ap); return r; } };
struct V { long y = 3; virtual int sum(int n, ...) { return -1; } };
struct D : virtual V { long z = 5; int sum(int n, ...) override; };
struct E : D { long q; };
namespace { struct N : A, B { int sum(int n, ...) override { return n; } Big big(int, ...) override { return {}; } double d(const char *, ...) override { return 1; } }; }
int callv(V *v), callb(B *b); int calln();
#if PART == 1
int C::sum(int n, ...) { va_list ap; va_start(ap, n); int r = k; while (n--) r += va_arg(ap, int); va_end(ap); return r; }
Big C::big(int n, ...) { va_list ap; va_start(ap, n); Big b{}; b.a[0] = k; for (int i = 0; i < n; i++) b.a[1] += va_arg(ap, long); va_end(ap); return b; }
int D::sum(int n, ...) { va_list ap; va_start(ap, n); int r = z; while (n--) r += va_arg(ap, int); va_end(ap); return r; }
#endif
#if PART == 2
int callv(V *v) { return v->sum(9, 1, 2, 3, 4, 5, 6, 7, 8, 9); }
int callb(B *b) { Big g = b->big(8, 1L, 2L, 3L, 4L, 5L, 6L, 7L, 8L); printf("%g ", b->d("didddddddd", 1.5, 2, 1., 2., 3., 4., 5., 6., 7., 8.)); return b->sum(8, 1, 2, 3, 4, 5, 6, 7, 8) + g.a[0] * 1000 + g.a[1] * 100000; }
int calln() { N n; B *b = &n; return b->sum(5); }
#endif
#if PART == 1
int main() { C c(7); D d; E e; V v; printf("%d %d %d %d %d\n", callb(&c), callv(&d), callv(&e), callv(&v), calln()); }
#endif
