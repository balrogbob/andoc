// Variadic calls in both directions: andoc calling the C library's printf and
// vsnprintf with doubles, integers and pointers in every slot; gcc calling
// andoc variadic functions that read every kind of value with va_arg
// (integers, doubles from the integer slot, structs by value and by pointer,
// va_copy); andoc variadic functions forwarding their va_list to vsnprintf.
// Unprototyped calls put floating values in both registers too.
#include "common.h"

typedef struct { int a, b; } P2;                 // 8 bytes: by value
typedef struct { i64 a, b, c; } L3;              // 24 bytes: by pointer
typedef struct { char c[3]; } C3;                // 3 bytes: by pointer

#ifdef ABI_CALLEE
// kinds: i int, l i64, d double, p pointer (string), s P2, t L3, c C3
i64 vsum(const char *kinds, ...) {
  va_list ap;
  va_start(ap, kinds);
  i64 sum = 0;
  for (const char *k = kinds; *k; k++) {
    switch (*k) {
    case 'i': { int v = va_arg(ap, int); printf(" i%d", v); sum += v; break; }
    case 'l': { i64 v = va_arg(ap, i64); printf(" l%lld", v); sum += v; break; }
    case 'd': { double v = va_arg(ap, double); printf(" d%.17g", v); sum += (i64)(v * 4); break; }
    case 'p': { const char *v = va_arg(ap, const char *); printf(" p%s", v); sum += *v; break; }
    case 's': { P2 v = va_arg(ap, P2); printf(" s%d,%d", v.a, v.b); sum += v.a * v.b; break; }
    case 't': { L3 v = va_arg(ap, L3); printf(" t%lld,%lld,%lld", v.a, v.b, v.c); sum += v.a + v.b + v.c; break; }
    case 'c': { C3 v = va_arg(ap, C3); printf(" c%d,%d,%d", v.c[0], v.c[1], v.c[2]); sum += v.c[2]; break; }
    }
  }
  va_end(ap);
  printf("\n");
  return sum;
}

// va_copy: the list is walked twice.
double vtwice(int n, ...) {
  va_list ap, aq;
  va_start(ap, n);
  va_copy(aq, ap);
  double s = 0;
  for (int i = 0; i < n; i++)
    s += va_arg(ap, double);
  for (int i = 0; i < n; i++)
    s += 10 * va_arg(aq, double);
  va_end(aq);
  va_end(ap);
  return s;
}

// Forwards to the C library's vsnprintf.
int fmt(char *buf, int n, const char *f, ...) {
  va_list ap;
  va_start(ap, f);
  int r = vsnprintf(buf, n, f, ap);
  va_end(ap);
  return r;
}

// Many named parameters: the variadic ones start on the stack.
int vlate(int a, double b, int c, double d, int e, ...) {
  va_list ap;
  va_start(ap, e);
  int x = va_arg(ap, int);
  double y = va_arg(ap, double);
  P2 z = va_arg(ap, P2);
  va_end(ap);
  printf("vlate %d %.17g %d %.17g %d %d %.17g %d %d\n", a, b, c, d, e, x, y, z.a, z.b);
  return a + c + e + x + z.a + z.b;
}

// Called without a prototype in the caller half.
double noproto(double a, int b, double c, double d) {
  printf("noproto %.17g %d %.17g %.17g\n", a, b, c, d);
  return a + b + c + d;
}
#else
i64 vsum(const char *kinds, ...);
double vtwice(int n, ...);
int fmt(char *buf, int n, const char *f, ...);
int vlate(int a, double b, int c, double d, int e, ...);
double noproto();

int main(void) {
  P2 s = {3, -4};
  L3 t = {100, 200, 300};
  C3 c = {{1, 2, 3}};
  printf("andoc->printf %d %.17g %s %lld %.17g %c %.3f %d %g\n", 1, 0.1, "two", 3ll, -4.5, 'x',
         2.0 / 3, -7, 1e300);
  printf("%.17g %.17g %.17g %.17g %.17g\n", 1.0, 2.0, 3.0, 4.0, 5.0);
  printf("vsum %lld\n", vsum("idid", 1, 2.5, 3, -4.25));
  printf("vsum %lld\n", vsum("ddddddd", 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0));
  printf("vsum %lld\n", vsum("lpsdtci", 1ll << 40, "abc", s, 0.5, t, c, 9));
  printf("vsum %lld\n", vsum("tttss", t, t, t, s, s));
  printf("vtwice %.17g\n", vtwice(5, 1.5, 2.5, 3.5, 4.5, 5.5));
  char buf[200];
  int r = fmt(buf, sizeof buf, "%d|%.17g|%s|%lld|%x|%.2f", -12, 3.25, "str", -5ll, 255u, 9.125);
  printf("fmt %d %s\n", r, buf);
  printf("vlate %d\n", vlate(1, 2.5, 3, 4.5, 5, 6, 7.25, s));
  printf("noproto %.17g\n", noproto(1.5, 2, 3.25, 4.125));
  return 0;
}
#endif
