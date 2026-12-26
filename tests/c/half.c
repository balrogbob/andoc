// _Float16, and __fp16 on arm64. Conversions and arithmetic are compared with
// a rounding that is written out here.
#include <string.h>
#include "test.h"

typedef _Float16 H;

static unsigned bits(H h) { unsigned short s; memcpy(&s, &h, 2); return s; }
static H half(unsigned b) { unsigned short s = b; H h; memcpy(&h, &s, 2); return h; }

static double value(unsigned b) {
  int e = b >> 10 & 31, m = b & 1023;
  double v = e == 31 ? (m ? __builtin_nan("") : __builtin_inf()) : e ? 1024 + m : m;
  for (int i = e ? e : 1; e != 31 && i < 25; i++) v /= 2;
  for (int i = 25; e != 31 && i < e; i++) v *= 2;
  return b >> 15 ? -v : v;
}

// The half nearest to v; the even one of two.
static unsigned nearest(double v) {
  unsigned sign = __builtin_signbit(v) ? 0x8000 : 0, lo = 0, hi = 0x7c00;
  if (v != v) return 0x7e00;
  double a = sign ? -v : v;
  if (a >= 65520) return sign | 0x7c00;
  while (hi - lo > 1) {
    unsigned m = (lo + hi) / 2;
    if (value(m) <= a) lo = m; else hi = m;
  }
  double top = hi == 0x7c00 ? 65536 : value(hi), d = (a - value(lo)) - (top - a);
  return sign | (d > 0 || (d == 0 && (lo & 1)) ? hi : lo);
}

static unsigned rnd(void) { static unsigned long long s = 1; s = s * 6364136223846793005u + 1442695040888963407u; return s >> 33; }
static int same(H h, unsigned want) { return (want & 0x7fff) > 0x7c00 ? h != h : bits(h) == want; }

__attribute__((noinline)) H add(H a, H b) { return a + b; }
__attribute__((noinline)) H sub(H a, H b) { return a - b; }
__attribute__((noinline)) H mul(H a, H b) { return a * b; }
__attribute__((noinline)) H div_(H a, H b) { return a / b; }
__attribute__((noinline)) H of_double(double d) { return d; }
__attribute__((noinline)) H of_float(float d) { return d; }
__attribute__((noinline)) H of_long_double(long double d) { return d; }
__attribute__((noinline)) H of_int(int d) { return d; }
__attribute__((noinline)) H through(H *p, H a) { H *q = &a; *q += *p; *p = a; return *q; }

static H table[] = {1, 2.5, 1.0 / 3, 65520, -0.0, 1e-7}, one = 1.1f16;
struct S { char c; H h; H a[2]; } s = {1, 2, {3, 4}};

int main(void) {
  ASSERT(2, sizeof(H));
  ASSERT(2, _Alignof(H));
  ASSERT(2, sizeof(one + one));
  ASSERT(2, sizeof(one + 1));
  ASSERT(4, sizeof(one + 1.0f));
  ASSERT(0x3c00, bits(table[0]));
  ASSERT(0x4100, bits(table[1]));
  ASSERT(0x3555, bits(table[2]));
  ASSERT(0x7c00, bits(table[3]));
  ASSERT(0x8000, bits(table[4]));
  ASSERT(2, bits(table[5]));
  ASSERT(0x3c66, bits(one));

  int bad = 0;
  for (unsigned b = 0; b < 65536; b++) {
    H h = half(b);
    double d = h, v = value(b);
    bad += !(d == v || (d != d && v != v)) || !same(of_double(d), b) || !same(of_float(h), b) || !same(of_long_double(h), b);
    bad += !same(-h, b ^ 0x8000);
  }
  ASSERT(0, bad);
  for (int i = 0; i < 20000; i++) {
    // near a tie, or anywhere
    unsigned b = rnd() % 0x7c00, x = rnd() & 0xffff, y = rnd() & 0xffff;
    double lo = value(b), hi = b == 0x7bff ? 65536 : value(b + 1), d = (lo + hi) / 2;
    if (i & 1) d *= 1 + ((int)(rnd() % 3) - 1) * 0x1p-52;
    if (i & 2) d = (rnd() % 100000) * 0.7;
    if (i & 4) d = -d;
    bad += !same(of_double(d), nearest(d));
    bad += !same(of_float((float)d), nearest((float)d));
    bad += !same(of_long_double(d), nearest(d));
    H p = half(x), q = half(y);
    double u = value(x), w = value(y);
    bad += !same(add(p, q), nearest(u + w)) || !same(sub(p, q), nearest(u - w));
    bad += !same(mul(p, q), nearest(u * w)) || !same(div_(p, q), nearest(u / w));
    bad += (p < q) != (u < w) || (p <= q) != (u <= w) || (p == q) != (u == w) || (p != q) != (u != w) || !p != !u;
    int n = (int)(rnd() % 300000) - 150000;
    bad += !same(of_int(n), nearest(n));
  }
  ASSERT(0, bad);

  H t = 4, g = 1.5;
  ASSERT(0x4580, bits(through(&g, t)));
  ASSERT(0x4580, bits(g));
  ASSERT(0x4400, bits(t));
  t++; --t; t += 0.5; t *= 2;
  ASSERT(9, (int)t);
  s.a[1] += s.h; s.h = s.c;
  ASSERT(6, (int)s.a[1]);
  ASSERT(1, s.h == 1);
  volatile H v = 3; v = v * v;
  ASSERT(9, (int)v);
  ASSERT(5, (int)({ H z = 2; z * 2.5f; }));
  int k = 3; k *= (H)2.5;
  ASSERT(7, k);
  ASSERT(1, __builtin_isinf((H)1e9) != 0);
  ASSERT(1, bits(__builtin_inff16()) == 0x7c00);
  ASSERT(3, _Generic(one + one, float: 1, double: 2, _Float16: 3));
#ifdef __aarch64__
  __fp16 f = 1.0 / 3, f2 = f;
  ASSERT(4, sizeof(f + f2));
  ASSERT(1, _Generic(f * f2, float: 1, default: 2));
  f = f + f2;
  ASSERT(0x3955, *(unsigned short *)&f);
  float r;
  __asm__("fcvt %s0, %h1" : "=w"(r) : "w"(f));
  ASSERT(1, r == f);
  H m = 7;
  __asm__("fneg %s0, %s1" : "=w"(r) : "w"((float)m));
  ASSERT(-7, (int)r);
#endif
  printf("OK\n");
  return 0;
}
