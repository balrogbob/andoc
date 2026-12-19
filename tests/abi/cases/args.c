// More than 8 integer and FP arguments, mixed scalars with small integer types,
// and structs of mixed int/float members that pass in GP registers.
#include "../common.h"

typedef struct { long a; double b; } MI;     // 16 bytes, GP registers
typedef struct { float a, b; long c; } MF;   // 16 bytes, not an HFA

#ifdef ABI_CALLEE
long ni(long a0, long a1, long a2, long a3, long a4, long a5, long a6, long a7,
        long a8, int i8) {
  printf("ni %ld %ld %ld %ld %ld %ld %ld %ld %ld i8=%d\n", a0, a1, a2, a3, a4,
         a5, a6, a7, a8, i8);
  return a0 + a8 + i8;
}
double nd(double d0, double d1, double d2, double d3, double d4, double d5,
          double d6, double d7, double d8, float f) {
  printf("nd %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g f=%.9g\n",
         d0, d1, d2, d3, d4, d5, d6, d7, d8, f);
  return d8 + f;
}
double nm(int a, double d0, long b, double d1, int c, double d2, long e,
          double d3, double d4, double d5, double d6, double d7, double d8,
          float f, long g, long double h) {
  printf("nm %d %ld %d %ld f=%.9g g=%ld\n", a, b, c, e, f, g);
  printf("nm d %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n", d0, d1, d2, d3,
         d4, d5, d6);
#if defined(__x86_64__)
  // andoc's long double is binary128, gcc's is x87 80-bit: h is not compared.
  printf("nm d7 %.17g d8 %.17g h skipped\n", d7, d8);
#else
  printf("nm d7 %.17g d8 %.17g h %.17g\n", d7, d8, (double)h);
#endif
  return d0 + d8;
}
int sm(char c, short s, unsigned char u, unsigned short us, int i, unsigned j,
       long l, unsigned long ul, float f, double d, long double ld) {
#if defined(__x86_64__)
  // Long double is not compared on x86_64 (see nm); ld is still passed.
  printf("sm %d %d %u %u %d %u %ld %lu %.9g %.17g ld skipped\n", c, s, u, us,
         i, j, l, ul, f, d);
#else
  printf("sm %d %d %u %u %d %u %ld %lu %.9g %.17g %.17g\n", c, s, u, us, i, j,
         l, ul, f, d, (double)ld);
#endif
  return c + s + u + us + i;
}
long mi_fn(MI a, int k, MI b, MF c, MI d, long e) {
  printf("mi %ld %.17g %d %ld %.9g %.9g %ld %ld %.17g %ld\n", a.a, a.b, k,
         b.a, c.a, c.b, c.c, d.a, d.b, e);
  return a.a + b.a + d.a + c.c;
}
#else
long ni(long, long, long, long, long, long, long, long, long, int);
double nd(double, double, double, double, double, double, double, double,
          double, float);
double nm(int, double, long, double, int, double, long, double, double, double,
          double, double, double, float, long, long double);
int sm(char, short, unsigned char, unsigned short, int, unsigned, long,
       unsigned long, float, double, long double);
long mi_fn(MI, int, MI, MF, MI, long);
#endif

#ifndef ABI_CALLEE
int main(void) {
  long r = ni(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
  printf("ret ni %ld\n", r);
  double d = nd(1, 2, 3, 4, 5, 6, 7, 8, 9.5, 0.25f);
  printf("ret nd %.17g\n", d);
  d = nm(1, 0.5, 2, 1.5, 3, 2.5, 4, 3.5, 4.5, 5.5, 6.5, 7.5, 8.5, 9.25f, 10,
         11.75L);
  printf("ret nm %.17g\n", d);
  int s = sm(-3, -300, 200, 60000, -70000, 4000000000u, -5L, 6000000000UL,
             1.5f, 2.25, 3.125L);
  printf("ret sm %d\n", s);
  MI a = {5, 6.5}, b = {7, -8.25}, dd = {9, 10.75};
  MF c = {1.5f, 2.5f, 99};
  long m = mi_fn(a, 4, b, c, dd, 1000);
  printf("ret mi %ld\n", m);
  return 0;
}
#endif
