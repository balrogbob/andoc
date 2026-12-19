// __int128 across the calling convention: 128-bit arguments and results mixed
// with int, long, char and short arguments, more arguments than registers, an
// __int128 after an int on aarch64 (the even register pair x2:x3 is used and
// x1 is skipped), a struct with an __int128 member passed and returned in
// registers, a struct holding only an __int128, variadic __int128 arguments,
// and a function pointer whose callee is in the other half.
#include "../common.h"
#include <stdarg.h>

typedef __int128 i128;
typedef unsigned __int128 u128;

struct Pair { int tag; i128 v; };
struct OnlyI128 { i128 v; };

static void pr(const char *tag, u128 v) {
  printf("%s %016llx%016llx\n", tag, (unsigned long long)(v >> 64), (unsigned long long)v);
}

i128 xi_add(int a, i128 b);
i128 xi_many(i128 a, int b, i128 c, long d, i128 e, long f, i128 g, int h, i128 i);
u128 xi_mixed(long a, u128 b, signed char c, i128 d, short e, u128 f, int g, i128 h, u128 i);
struct Pair xi_pair(struct Pair p);
struct OnlyI128 xi_only(struct OnlyI128 o);
i128 xi_skip(int a, i128 b, int c, i128 d);
i128 xi_va(int n, ...);
i128 xi_callback(i128 (*fn)(i128, i128), i128 a, i128 b);

#ifdef ABI_CALLEE
i128 xi_add(int a, i128 b) {
  printf("xi_add %d %016llx%016llx\n", a, (unsigned long long)((u128)b >> 64), (unsigned long long)b);
  return a + b;
}
i128 xi_many(i128 a, int b, i128 c, long d, i128 e, long f, i128 g, int h, i128 i) {
  pr("xi_many a", (u128)a); pr("xi_many c", (u128)c); pr("xi_many e", (u128)e);
  pr("xi_many g", (u128)g); pr("xi_many i", (u128)i);
  printf("xi_many %d %ld %ld %d\n", b, d, f, h);
  return a + b * (i128)3 + c - (i128)d + e * (i128)2 - (i128)f + g - (i128)h + i;
}
u128 xi_mixed(long a, u128 b, signed char c, i128 d, short e, u128 f, int g, i128 h, u128 i) {
  printf("xi_mixed %ld %d %d %d\n", a, c, e, g);
  pr("xi_mixed b", b); pr("xi_mixed d", (u128)d); pr("xi_mixed f", f);
  pr("xi_mixed h", (u128)h); pr("xi_mixed i", i);
  return (u128)a + b + (u128)(long)c + (u128)d + (u128)(long)e + f + (u128)g + (u128)h + i;
}
struct Pair xi_pair(struct Pair p) {
  printf("xi_pair tag %d\n", p.tag);
  pr("xi_pair v", (u128)p.v);
  p.v = p.v * 2;
  p.tag++;
  return p;
}
struct OnlyI128 xi_only(struct OnlyI128 o) {
  pr("xi_only v", (u128)o.v);
  o.v = -o.v;
  return o;
}
i128 xi_skip(int a, i128 b, int c, i128 d) {
  printf("xi_skip %d %d\n", a, c);
  pr("xi_skip b", (u128)b); pr("xi_skip d", (u128)d);
  return a + b * 10 + c * 100 + d * 1000;
}
i128 xi_va(int n, ...) {
  va_list ap;
  va_start(ap, n);
  i128 s = 0;
  for (int k = 0; k < n; k++) {
    if (k % 3 == 0) s += va_arg(ap, int);
    else if (k % 3 == 1) s += va_arg(ap, i128);
    else s += va_arg(ap, long);
  }
  va_end(ap);
  return s;
}
i128 xi_callback(i128 (*fn)(i128, i128), i128 a, i128 b) {
  i128 r = fn(a, b);
  pr("xi_callback r", (u128)r);
  return r;
}
#endif

#ifndef ABI_CALLEE
static i128 mul_add(i128 a, i128 b) { return a * 1000 + b; }

int main(void) {
  i128 big = ((i128)0x0123456789abcdefLL << 64) | 0xfedcba9876543210ULL;
  pr("add", (u128)xi_add(-3, (i128)1 << 90));
  pr("many", (u128)xi_many(big, 2, 3, 4, -big, 6, big, 8, 9));
  pr("mixed", xi_mixed(1, (u128)big, -3, -big, -5, (u128)big, 7, (i128)8, (u128)9));
  struct Pair p = {5, big};
  struct Pair q = xi_pair(p);
  pr("pair v", (u128)q.v);
  printf("pair tag %d\n", q.tag);
  struct OnlyI128 o = {big};
  pr("only", (u128)xi_only(o).v);
  pr("skip", (u128)xi_skip(2, big, -3, big));
  pr("va", (u128)xi_va(6, 1, big, 3L, -4, (i128)5, 6L));
  pr("callback", (u128)xi_callback(mul_add, big, 77));
  return 0;
}
#endif
