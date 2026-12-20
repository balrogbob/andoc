// Function pointers across the boundary: callbacks with mixed arguments and
// struct results called from the other side, function pointers returned,
// the C library's qsort calling a comparator, and a recursive ping-pong
// between the two halves.
#include "common.h"

typedef struct { double x, y; } V2;            // 16 bytes: by pointer
typedef struct { int a, b; } P2;               // 8 bytes: by value
typedef double (*mixfn)(int, double, P2, V2, float, i64);
typedef V2 (*vfn)(V2, V2);
void qsort(void *, usize, usize, int (*)(const void *, const void *));

#ifdef ABI_CALLEE
static double mixer(int a, double b, P2 p, V2 v, float f, i64 l) {
  printf("mixer %d %.17g %d %d %.17g %.17g %.9g %lld\n", a, b, p.a, p.b, v.x, v.y, f, l);
  return a + b + p.a + p.b + v.x + v.y + f + l;
}
static V2 vadd(V2 a, V2 b) { V2 r = {a.x + b.x, a.y + b.y}; return r; }
static V2 vsub(V2 a, V2 b) { V2 r = {a.x - b.x, a.y - b.y}; return r; }
mixfn get_mixer(void) { return mixer; }
vfn get_vfn(int k) { return k ? vsub : vadd; }
double call_mix(mixfn f, int k) {
  P2 p = {k, -k};
  V2 v = {0.5 * k, 0.25 * k};
  return f(k, 1.5, p, v, 2.5f, (i64)k << 33);
}
V2 apply(vfn f, V2 a, V2 b) { return f(a, b); }
static int cmp_int(const void *a, const void *b) {
  int x = *(const int *)a, y = *(const int *)b;
  return x < y ? -1 : x > y;
}
void sort_ints(int *v, int n) { qsort(v, n, sizeof(int), cmp_int); }
int pong(int (*ping)(int, double), int n) { return n <= 0 ? 0 : ping(n - 1, n * 0.5) + 1; }
#else
mixfn get_mixer(void);
vfn get_vfn(int);
double call_mix(mixfn, int);
V2 apply(vfn, V2, V2);
void sort_ints(int *, int);
int pong(int (*)(int, double), int);

static double my_mixer(int a, double b, P2 p, V2 v, float f, i64 l) {
  printf("my_mixer %d %.17g %d %d %.17g %.17g %.9g %lld\n", a, b, p.a, p.b, v.x, v.y, f, l);
  return a * b + p.a * p.b + v.x * v.y + f - l;
}
static V2 my_vmul(V2 a, V2 b) { V2 r = {a.x * b.x, a.y * b.y}; return r; }
static int ping(int n, double d) {
  printf("ping %d %.17g\n", n, d);
  return pong(ping, n) * 2;
}

int main(void) {
  P2 p = {7, 8};
  V2 v = {1.25, -2.5}, w = {3, 4};
  mixfn m = get_mixer();
  printf("mix %.17g\n", m(1, 2.5, p, v, 3.5f, 1ll << 40));
  printf("call_mix own %.17g\n", call_mix(m, 3));
  printf("call_mix mine %.17g\n", call_mix(my_mixer, 5));
  V2 r = get_vfn(0)(v, w);
  printf("vadd %.17g %.17g\n", r.x, r.y);
  r = apply(get_vfn(1), v, w);
  printf("vsub %.17g %.17g\n", r.x, r.y);
  r = apply(my_vmul, v, w);
  printf("vmul %.17g %.17g\n", r.x, r.y);
  int a[9] = {5, -1, 9, 3, 3, 0, -7, 100, 2};
  sort_ints(a, 9);
  for (int i = 0; i < 9; i++)
    printf(" %d", a[i]);
  printf("\n");
  printf("ping %d\n", ping(6, 0));
  return 0;
}
#endif
