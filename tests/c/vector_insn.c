// __builtin_andoc_insn and its kin (docs/SIMD.md).
#if !__has_builtin(__builtin_andoc_insn)
#include <stdio.h>
int main(void) { printf("OK\n"); return 0; }
#else
#include "test.h"

typedef int v4si __attribute__((vector_size(16)));
typedef short v8hi __attribute__((vector_size(16)));
typedef signed char v16qi __attribute__((vector_size(16)));
typedef float v4sf __attribute__((vector_size(16)));
typedef struct { v4si v[2]; } pair;

static int sum(v4si v) { return v[0] + 10 * v[1] + 100 * v[2] + 1000 * v[3]; }

#ifdef __x86_64__
#define ADD(a, b) __builtin_andoc_insn(v4si, "{m} paddd %2, %0", a, b)
#define SHUF(a, n) __builtin_andoc_insn(v4si, "{m} pshufd %2, %1, %0", a, n)
static int mask(v16qi a) { return __builtin_andoc_insn(int, "pmovmskb %1, %k0", a); }
static unsigned char low(v4si a) { return __builtin_andoc_insn(unsigned char, "movd %1, %k0", a); }
static int same(v4si a, v4si b) {
  return __builtin_andoc_insn(int, "movdqa %1, %%xmm15; psubd %2, %%xmm15; movd %%xmm15, %k0", a, b);
}
static float sqrts(float x) { return __builtin_andoc_insn(float, "sqrtss %1, %0", x); }

static void more(v4si *p) {
  ASSERT(0x8001, mask((v16qi){-1, [15] = -5}));
  ASSERT(0x44, low((v4si){0x11223344}));
  ASSERT(-4, same(p[0], p[1]));
  float f = 9;
  ASSERT(3, (int)sqrts(f));
  v4si l = __builtin_andoc_load_insn(v4si, "movdqu %1, %0", *(v4si *)((char *)p + 4));
  ASSERT(2 + 30 + 400 + 5000, sum(l));
  __builtin_andoc_store_insn("movups %1, %0", p[1], l);
  ASSERT(2 + 30 + 400 + 5000, sum(p[1]));
  long long v = 6, base = 36;
  ASSERT(48, (int)__builtin_andoc_insn(long long, "leaq (%1,%2,2), %0", base, v));
}
#else
#define ADD(a, b) __builtin_andoc_insn(v4si, "add %0.4s, %1.4s, %2.4s", a, b)
#define SHUF(a, n) __builtin_andoc_insn(v4si, "ext %0.16b, %1.16b, %1.16b, #%2", a, n)
static pair load2(int *p) { return __builtin_andoc_load_insn(pair, "ld2 {%S0.4s, %T0.4s}, %1", *(int (*)[8])p); }
static void store2(int *p, pair v) { __builtin_andoc_store_insn("st1 {%S1.4s, %T1.4s}, %0", *(int (*)[8])p, v); }
static v16qi look(pair t, v16qi i) { return __builtin_andoc_insn(v16qi, "tbl %0.16b, {%S1.16b, %T1.16b}, %2.16b", t, i); }
static v8hi mul(v8hi a, v8hi b, v8hi c, v8hi d) {
  return __builtin_andoc_insn(v8hi, "mla %0.8h, %2.8h, %3.h[7]", a, b, c) + d;
}

static void more(v4si *p) {
  int a[8] = {1, 2, 3, 4, 5, 6, 7, 8}, b[8];
  pair q = load2(a);
  ASSERT(1 + 30 + 500 + 7000, sum(q.v[0]));
  ASSERT(2 + 40 + 600 + 8000, sum(q.v[1]));
  store2(b, q);
  ASSERT(2, b[4]);
  ASSERT(8, b[7]);
  ASSERT(8 + 0 + 200 + 1000, sum((v4si)look(q, (v16qi){28, 29, 30, 31, -1, -1, -1, -1, 16, 17, 18, 19, 0, 1, 2, 3})));
  q = __builtin_andoc_load_insn(pair, "ld2 {%S0.s, %T0.s}[1], %1", *(int (*)[2])(a + 5), q);
  ASSERT(1 + 60 + 500 + 7000, sum(q.v[0]));
  ASSERT(2 + 70 + 600 + 8000, sum(q.v[1]));
  v8hi one = {1, 1, 1, 1, 1, 1, 1, 1}, n = {[7] = 5};
  ASSERT(5 * 3 + 2, mul(one, one * 3, n, one)[2]);
  float f = 9;
  ASSERT(3, (int)__builtin_andoc_insn(float, "fsqrt %s0, %s1", f));
}
#endif

int main(void) {
  static v4si t[3] = {{1, 2, 3, 4}, {5, 6, 7, 8}};
  ASSERT(6 + 80 + 1000 + 12000, sum(ADD(t[0], t[1])));
  v4si x = t[0];
  for (int i = 0; i < 5; i++)
    x = ADD(x, t[1]);
  ASSERT(26 + 320 + 3800 + 44000, sum(x));
#ifdef __x86_64__
  ASSERT(4 + 30 + 200 + 1000, sum(SHUF(t[0], 0x1b)));
#else
  ASSERT(2 + 30 + 400 + 1000, sum(SHUF(t[0], 4)));
#endif
  more(t);
  printf("OK\n");
  return 0;
}
#endif
