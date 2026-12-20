// andoc-only
// long double is double on Windows: same size, format and passing rules
// (xmm registers, 8-byte slots, varargs read from the integer slot). The
// reference is this file built by gcc with long double replaced by double
// (mingw gcc's own long double is the x87 format, so it is not compared).
#include "common.h"
#ifdef REF_GCC
typedef double LD;
#else
typedef long double LD;
#endif
typedef struct { LD x; int k; } SL;

#ifdef ABI_CALLEE
LD lsum(LD a, int b, LD c, float d, LD e, LD f) {
  printf("lsum %.17g %d %.17g %.9g %.17g %.17g\n", (double)a, b, (double)c, d, (double)e, (double)f);
  return a + b + c + d + e + f;
}
LD lops(LD a, LD b) {
  LD t = a / b - a * b;
  if (a < b) t += 1;
  if (a == b) t += 2;
  if (a != b) t += 4;
  if (!(a >= b)) t += 8;
  return -t;
}
i64 lconv(LD a, u64 *u, float *f, double *d) {
  *u = (u64)a;
  *f = (float)a;
  *d = (double)a;
  return (i64)a;
}
LD lfrom(i64 a, u64 b, int c, unsigned d, float e, double f) {
  return (LD)a + (LD)b + (LD)c + (LD)d + (LD)e + (LD)f;
}
LD lvar(int n, ...) {
  va_list ap;
  va_start(ap, n);
  LD s = 0;
  for (int i = 0; i < n; i++)
    s = s * 10 + va_arg(ap, LD);
  va_end(ap);
  return s;
}
SL lstruct(SL a, SL b) { a.x += b.x * b.k; a.k += b.k; return a; }
LD lconst(void) { return (LD)1.0 / 3 + (LD)0.1; }
int lbool(LD a) { return a ? 1 : 0; }
#else
LD lsum(LD, int, LD, float, LD, LD);
LD lops(LD, LD);
i64 lconv(LD, u64 *, float *, double *);
LD lfrom(i64, u64, int, unsigned, float, double);
LD lvar(int, ...);
SL lstruct(SL, SL);
LD lconst(void);
int lbool(LD);

int main(void) {
  printf("sizeof %d %d\n", (int)sizeof(LD), (int)_Alignof(LD));
  printf("lsum %.17g\n", (double)lsum(0.1L, 2, 0.3L, 0.5f, -7.25L, 1e10L));
  printf("lops %.17g %.17g\n", (double)lops(3, 7), (double)lops(2.5L, 2.5L));
  u64 u; float f; double d;
  i64 r = lconv(12345678901.75L, &u, &f, &d);
  printf("lconv %lld %llu %.9g %.17g\n", r, u, f, d);
  r = lconv(-3.5L, &u, &f, &d);
  printf("lconv %lld %.9g %.17g\n", r, f, d);
  printf("lfrom %.17g\n", (double)lfrom(-5, 1ull << 63, -7, 4000000000u, 0.25f, 1e-3));
  printf("lvar %.17g\n", (double)lvar(4, (LD)1.0, (LD)2, (LD)3.5, (LD)4));
  printf("printf %.17g %.17g\n", (double)(LD)0.1, (double)((LD)1 / 7));
  SL a = {1.5L, 2}, b = {0.25L, 4};
  SL c = lstruct(a, b);
  printf("lstruct %.17g %d\n", (double)c.x, c.k);
  printf("lconst %.17g\n", (double)lconst());
  printf("lbool %d %d\n", lbool(0.0L), lbool(-0.5L));
  return 0;
}
#endif
