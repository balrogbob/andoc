// Functions with a short way out: the prologue is only on the way that needs it
// (ir_shrink.c). Each is checked against a plain computation, with values that
// must survive in the caller's callee-saved registers.
#include "test.h"

#define NI __attribute__((noinline))
static int calls;
NI static int f(int x) { calls++; return x * 3 + 1; }
NI static int g(int x, int y) { calls++; return x - 2 * y; }
NI static double fd(double x) { calls++; return x * 0.5; }

NI static int null_test(int *p) {
  if (!p)
    return 0;
  int r = f(*p);
  return r + f(p[1]) + *p;
}
// The value returned is the same variable on both ways.
NI static int shared_ret(int *p, int n) {
  int s = n;
  if (n < 10)
    goto out;
  s = f(n);
  for (int i = 0; i < 4; i++)
    s += g(p[i], s);
out:
  return s;
}
// Two ways into the part with calls.
NI static long two_ways(long a, long b, long c) {
  if (a > 100) {
    if (b == 0)
      return c;
    a -= b;
  } else if (a < 0) {
    return -a;
  } else {
    b += c;
  }
  return f((int)a) + a * b + g((int)b, (int)c) - c;
}
// A loop without calls before, that leaves for one with calls.
NI static int scan(const char *s, int key) {
  int n = 0;
  for (; *s; s++, n++)
    if (*s == key) {
      int t = 0;
      for (int i = 0; i < 3; i++)
        t += f(s[0] + i) + n;
      return t;
    }
  return -n;
}
// Arguments on the stack, a frame slot, floating values across calls.
NI static int many(int a, int b, int c, int d, int e, int h, int i, int j, int k) {
  if (a == 0)
    return i + j * k;
  return f(b) + g(c, d) + f(e + h) + i * j - k;
}
NI static int slot(int n) {
  if (n < 0)
    return n;
  int v[4] = {n, n + 1, n + 2, n + 3};
  int *volatile p = v;
  p[1] += f(p[0]);
  return v[0] + v[1] + v[2] + v[3];
}
NI static double fp(double x, double y, int n) {
  if (n == 0)
    return x + y;
  double t = fd(x);
  return t * y + fd(y) - x;
}
NI static int cases(int n, int m) {
  switch (n) {
  case 0: return m;
  case 1: return m + 1;
  case 2: return f(m) + m;
  case 3: m = f(m); return g(m, n) + m;
  }
  return -m;
}
NI static int rec(int n) { return n < 2 ? n : rec(n - 1) + rec(n - 2); }
NI static void nothing(int **p) {
  if (*p) {
    int *q = *p;
    *p = 0;
    *q = f(*q);
    q[1] = f(q[1]);
  }
}
NI static int maybe(int a, ...) {
  if (!a)
    return 5;
  __builtin_va_list ap;
  __builtin_va_start(ap, a);
  int s = 0;
  while (a--)
    s += f(__builtin_va_arg(ap, int));
  __builtin_va_end(ap);
  return s;
}

int main(void) {
  int v[4] = {5, 7, 11, 13};
  // These are live across all the calls.
  long k1 = 11, k2 = 22, k3 = 33, k4 = 44, k5 = 55, k6 = 66;
  for (int r = 0; r < 3; r++) {
    ASSERT(0, null_test(0));
    ASSERT(43, null_test(v));
    ASSERT(3, shared_ret(v, 3));
    ASSERT(38, shared_ret(v, 11));
    ASSERT(9, two_ways(200, 0, 9));
    ASSERT(4, two_ways(-4, 1, 2));
    ASSERT(10 + 3 * 7 + 7 - 2 * 5 - 5, two_ways(3, 2, 5));
    ASSERT(3 * 101 + 1 + 101 * 99 + 99 - 2 * 5 - 5, two_ways(200, 99, 5));
    ASSERT(-5, scan("hello", 'x'));
    ASSERT(3 * (3 * 'l' + 1) + 9 + 6, scan("hello", 'l'));
    ASSERT(7 + 8 * 9, many(0, 2, 3, 4, 5, 6, 7, 8, 9));
    ASSERT(7 + 3 - 8 + 34 + 56 - 9, many(1, 2, 3, 4, 5, 6, 7, 8, 9));
    ASSERT(-2, slot(-2));
    ASSERT(4 * 2 + 6 + 7, slot(2));
    ASSERT(1, fp(1.5, 2.5, 0) == 4.0);
    ASSERT(1, fp(1.5, 2.5, 1) == 0.75 * 2.5 + 1.25 - 1.5);
    ASSERT(8, cases(0, 8));
    ASSERT(9, cases(1, 8));
    ASSERT(33, cases(2, 8));
    ASSERT(25 - 6 + 25, cases(3, 8));
    ASSERT(-8, cases(4, 8));
    ASSERT(144, rec(12));
    int w[2] = {1, 2}, *p = w;
    nothing(&p);
    nothing(&p);
    ASSERT(4, w[0]);
    ASSERT(7, w[1]);
    ASSERT(5, maybe(0));
    ASSERT(4 + 7 + 10, maybe(3, 1, 2, 3));
    k1 += k2, k2 += k3, k3 += k4, k4 += k5, k5 += k6, k6 += r;
  }
  ASSERT(1, k1 == 11 + 22 + 55 + 132 && k6 == 69);
  ASSERT(1, calls == 84);
  printf("OK\n");
  return 0;
}
