// regs.c - values that live in registers and in spill slots across a throw.
#include "eh.h"

typedef unsigned long long u64;

// Overwrites every callee-saved register, then throws.
static NOINLINE void clobber(int v) {
#if __x86_64__
  __asm__ volatile("mov $-1, %%rbx\nmov $-1, %%r12\nmov $-1, %%r13\nmov $-1, %%r14\nmov $-1, %%r15"
                   ::: "rbx", "r12", "r13", "r14", "r15", "memory");
#else
  __asm__ volatile("mov x19, #-1\nmov x20, #-1\nmov x21, #-1\nmov x22, #-1\nmov x23, #-1\n"
                   "mov x24, #-1\nmov x25, #-1\nmov x26, #-1\nmov x27, #-1\nmov x28, #-1\n"
                   "movi v8.16b, #255\nmovi v9.16b, #255\nmovi v10.16b, #255\nmovi v11.16b, #255\n"
                   "movi v12.16b, #255\nmovi v13.16b, #255\nmovi v14.16b, #255\nmovi v15.16b, #255"
                   ::: "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28",
                   "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "memory");
#endif
  if (v)
    throw_int(v);
}

static NOINLINE void integers(u64 a, u64 b, int v) {
  u64 c = a + b, d = a * 3, e1 = b * 5, f = a ^ b, g = a - b, h = a << 3, i = b << 5, j = c * 7,
      k = d + e1, l = f * 11, m = g * 13, n = h + i, o = j ^ k, p = l + m;
  TRY {
    clobber(v);
    puts("no throw");
  } CATCH(_ZTIi, printf("caught %d\n", *(int *)e);)
  printf("%llu %llu %llu %llu %llu %llu %llu %llu\n", a, b, c, d, e1, f, g, h);
  printf("%llu %llu %llu %llu %llu %llu %llu %llu\n", i, j, k, l, m, n, o, p);
}

static NOINLINE void doubles(double a, double b, int v) {
  double c = a + b, d = a * 3, e1 = b * 5, f = a / b, g = a - b, h = a * 8, i = b * 32, j = c * 7,
         k = d + e1, l = f * 11;
  float m = (float)a * 0.5f, n = (float)b * 0.25f;
  TRY {
    clobber(v);
    puts("no throw");
  } CATCH(_ZTIi, printf("caught %d %g %g\n", *(int *)e, a, l);)
  printf("%g %g %g %g %g %g %g %g %g %g %g %g %g %g\n", a, b, c, d, e1, f, g, h, i, j, k, l, m, n);
}

// The handler sees the values at the time of the throw, not later ones.
static NOINLINE void changes(int n) {
  int step = 0;
  u64 sum = 0;
  double x = 1;
  TRY {
    for (step = 1; step < 10; step++) {
      sum += (u64)step * 100;
      x *= 1.5;
      clobber(step == n ? n : 0);
      sum += 1;
    }
  } CATCH(_ZTIi, printf("at step %d, sum %llu, x %g\n", step, sum, x);)
  printf("after: %d %llu %g\n", step, sum, x);
}

// A try in a loop, with values that change around it.
static NOINLINE void loops(int n) {
  u64 a = 1, b = 2, thrown = 0;
  double d = 0;
  int table[16] = {0};
  for (int i = 0; i < n; i++) {
    a = a * 31 + b;
    TRY {
      table[i % 16] += i;
      if (i % 3 == 1)
        clobber(i);
      b += a >> 7;
    } CATCH(_ZTIi, thrown += (u64)*(int *)e; d += 0.5; if (i % 5 == 0) { __cxa_end_catch(); goto skip; })
    d += (double)(b % 10);
  skip:;
  }
  printf("%llu %llu %llu %g", a, b, thrown, d);
  for (int i = 0; i < 16; i++)
    printf(" %d", table[i]);
  puts("");
}

typedef struct { long long a, b, c; } Big;
typedef struct { double x, y; } Pair;
static NOINLINE Big make(long long n) {
  if (n > 5)
    throw_int((int)n);
  return (Big){n, n * 2, n * 3};
}
static NOINLINE Pair pair(double x) {
  if (x > 5)
    throw_double(x);
  return (Pair){x, -x};
}

// Results that a throw leaves unset, and structs that live over it.
static NOINLINE void structs(long long n) {
  Big big = {1, 2, 3};
  Pair p = {4, 5};
  TRY {
    big = make(n);
    p = pair((double)n * 2);
  } CATCH(0, puts("struct call threw");)
  printf("%lld %lld %lld %g %g\n", big.a, big.b, big.c, p.x, p.y);
}

int main(void) {
  integers(12345678901234, 987654321, 5);
  integers(1, 2, 0);
  doubles(1.25, 7.5, 6);
  doubles(1.25, 7.5, 0);
  changes(4);
  changes(20);
  loops(50);
  structs(1);
  structs(4);
  structs(7);
}
