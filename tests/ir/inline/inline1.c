#include <stdio.h>
static int add1(int x) { return x + 1; }
static inline int twice(int x) { return add1(add1(x)); }
static int clamp(int v, int lo, int hi) { if (v < lo) return lo; if (v > hi) return hi; return v; }
static int sum_arr(int *a, int n) { int s = 0; for (int i = 0; i < n; i++) s += a[i]; return s; }
static int with_slot(int k) { int buf[4]; for (int i = 0; i < 4; i++) buf[i] = k * i; return buf[k & 3] + buf[3]; }
static int early(int k) {
  if (k < 0) return -1;
  if (k == 0) return 0;
  switch (k) { case 1: return 10; case 2: return 20; default: break; }
  return k * 100;
}
static int gotoy(int k) {
  int r = 0;
  again:
  if (k > 0) { r += k; k--; goto again; }
  return r;
}
static void sink(int *p, int v) { *p = v; }
static int fill(int n) { int local[3] = {1, 2, 3}; int *q = local; return q[n % 3]; }
static int tr(int x) { return x ? 1 : 0; }
static int chain(int x) { return twice(x) + clamp(x, 0, 10) + early(x) + tr(x); }
int main(void) {
  int a[5] = {1, 2, 3, 4, 5};
  int t = 0, z = 0;
  for (int i = -3; i < 12; i++) t += chain(i) + with_slot(i & 3) + gotoy(i);
  sink(&z, 42);
  printf("%d %d %d %d\n", t, sum_arr(a, 5), z, fill(7));
  printf("%d %d\n", twice(5), clamp(50, 1, 9));
  return 0;
}
