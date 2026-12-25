// Loads that leave loops, are forwarded over stores of other types, or are
// folded into the instruction that reads them; exact divisions; values in
// registers around calls.
#include "test.h"
#include <sys/mman.h>
#include <unistd.h>

#define NI __attribute__((noinline))

// --- Which stores a load may pass ---
union IF { int i; float f; long l; double d; };
NI static int pun(union IF *u, float x) { int a = u->i; u->f = x; return u->i - a; }
NI static float pun_loop(union IF *u, int n) {
  float s = 0;
  for (int i = 0; i < n; i++) {
    s += u->f;
    u->i += 1 << 23;          // doubles the float
  }
  return s;
}
struct In { union IF u; int k; };
NI static int pun_nested(struct In *p, float x) { int a = p->u.i; p->u.f = x; return p->u.i != a; }
NI static int through_char(int *p, unsigned char *c, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    s += *p;
    c[i & 3]++;
  }
  return s;
}
NI static int same_type(int *p, int *q, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    s += *p;
    *q += i;
  }
  return s;
}
NI static int sign_differs(int *p, unsigned *q, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    s += *p;
    *q += 2;
  }
  return s;
}
NI static int by_memcpy(int *p, float f, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    s += *p >> 23;
    memcpy(p, &f, sizeof f);
    f *= 2;
  }
  return s;
}
NI static long pointers(long **pp, long *a, long *b, int n) {
  long s = 0;
  for (int i = 0; i < n; i++) {
    s += **pp;
    *pp = i & 1 ? a : b;
  }
  return s;
}
// Zero iterations: the load must not run.
NI static int guarded(int *p, int n) { int s = 0; for (int i = 0; i < n; i++) s += *p + i; return s; }
NI static int found(int **t, int n) {
  int s = 0;
  for (int i = 0; i < n; i++)
    if (t[i])
      s += *t[i];
  return s;
}
static int counter;
NI static void bump(void) { counter++; }
NI static int over_call(int n) { int s = 0; for (int i = 0; i < n; i++) { s += counter; bump(); } return s; }

// --- Exact and power-of-two divisions ---
struct S3 { char c[3]; }; struct S12 { int a[3]; }; struct S24 { long a[3]; }; struct S40 { long a[5]; };
struct S56 { long a[7]; };
#define DIFF(T) NI static long diff_##T(struct T *a, struct T *b) { return a - b; }
DIFF(S3) DIFF(S12) DIFF(S24) DIFF(S40) DIFF(S56)
#define CHECK_DIFF(T) do { static struct T x[200]; \
    for (int i = 0; i < 200; i += 13) for (int j = 0; j < 200; j += 7) ASSERT(i - j, diff_##T(x + i, x + j)); } while (0)
NI static int d8(int x) { return x / 8; }
NI static int r8(int x) { return x % 8; }
NI static int d2(int x) { return x / 2; }
NI static int r2(int x) { return x % 2; }
NI static long dl(long x) { return x / (1L << 40); }
NI static long rl(long x) { return x % (1L << 40); }
NI static int dmin(int x) { return x / (-2147483647 - 1); }

// --- Loads as operands, at the end of a page ---
NI static int op_add(int *p, int x) { return x + *p; }
NI static int op_sub(int *p, int x) { return x - *p; }
NI static int op_mul(int *p, int x) { return *p * x; }
NI static int op_and(int *p) { return *p & 0x7f0; }
NI static int op_cmp(int *p, int x) { return *p < x; }
NI static int op_test(int *p, int a, int b) { if (*p & 0x100) return a; return b; }
NI static float op_fsub(float *p, float x) { return x - *p; }
NI static int op_flt(float *p, float x) { return *p < x; }
NI static int op_fgt(float *p, float x) { return *p > x; }
NI static float op_fdiv(float *p, float x) { return *p / x; }
struct List { struct List *next; int v; };
// The loaded pointer is read again after the branch.
NI static int walk(struct List *l, struct List *end) {
  int s = 0;
  struct List *p = l->next;
  if (p != end)
    do {
      s = s * 3 + p->v;
      p = p->next;
    } while (p != end);
  return s;
}

// --- Block operations ---
struct B { char a; long b[9]; char c; };
NI static void copies(struct B *d, struct B *s) {
  for (int i = 0; i < 2; i++)
    memcpy(&d[i], &s[i], sizeof *d);
  memset(&s->b[1], 0, 24);
  memcpy(&s->b[4], &d->b[2], 17);
}

// --- Many doubles, some of them live at a call ---
NI static double mix(double a, double b, double c, double d) { return a + 2 * b + 3 * c + 4 * d; }
NI static double doubles(const double *p, int n) {
  double a = p[0], b = p[1], c = p[2], d = p[3], e = p[4], f = p[5], g = p[6], h = p[7], s = 0;
  for (int i = 0; i < n; i++) {
    double t = a * b + c * d, u = e * f - g * h, v = a - h, w = b - g, x = t + u, y = v * w;
    s += t * u + x * y + v - w;
    a += x / 64; b -= y / 64; c = t - c; d = u - d; e += v; f -= w; g = x - g; h = y - h;
    if (i % 3 == 2)
      s += mix(d, c, b, a);
  }
  return s + a + b + c + d + e + f + g + h;
}

int main() {
  union IF u;
  u.i = 5;
  ASSERT(0x3f800000 - 5, pun(&u, 1.0f));
  u.f = 1;
  ASSERT_DBL(31, pun_loop(&u, 5));
  struct In in = {{.i = 7}, 3};
  ASSERT(1, pun_nested(&in, 2));
  int k = 0;
  ASSERT(0x02020202, (through_char(&k, (unsigned char *)&k, 8), k));
  k = 1;
  ASSERT(1 + 1 + 2 + 4, same_type(&k, &k, 4));
  k = 1;
  ASSERT(1 + 3 + 5, sign_differs(&k, (unsigned *)&k, 3));
  k = 0;
  ASSERT(127 + 128, by_memcpy(&k, 1.0f, 3));
  long la = 10, lb = 200, *lp = &la;
  ASSERT(10 + 200 + 10 + 200, pointers(&lp, &la, &lb, 4));
  ASSERT(0, guarded(0, 0));
  int *t[3] = {0, &k, 0};
  k = 4;
  ASSERT(4, found(t, 3));
  ASSERT(0 + 1 + 2 + 3, over_call(4));

  CHECK_DIFF(S3); CHECK_DIFF(S12); CHECK_DIFF(S24); CHECK_DIFF(S40); CHECK_DIFF(S56);
  int xs[] = {0, 1, -1, 7, 8, -7, -8, -9, 2147483647, -2147483647, -2147483647 - 1};
  for (int i = 0; i < 11; i++) {
    volatile int x = xs[i], e = 8, two = 2, m = -2147483647 - 1;
    ASSERT(x / e, d8(x)); ASSERT(x % e, r8(x)); ASSERT(x / two, d2(x)); ASSERT(x % two, r2(x));
    if (x != m)
      ASSERT(0, dmin(x));
    volatile long y = (long)x << 32 | 77, b = 1L << 40;
    ASSERT(y / b, dl(y)); ASSERT(y % b, rl(y));
  }
  ASSERT(1, dmin(-2147483647 - 1));

  long page = sysconf(_SC_PAGESIZE);
  char *m = mmap(0, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  mprotect(m + page, page, PROT_NONE);
  int *ip = (int *)(m + page) - 1;
  *ip = 0x1234;
  ASSERT(0x1235, op_add(ip, 1)); ASSERT(1 - 0x1234, op_sub(ip, 1)); ASSERT(3 * 0x1234, op_mul(ip, 3));
  ASSERT(0x230, op_and(ip)); ASSERT(0, op_cmp(ip, 5)); ASSERT(1, op_cmp(ip, 0x1235));
  ASSERT(8, op_test(ip, 7, 8));
  *ip = 0x100;
  ASSERT(7, op_test(ip, 7, 8));
  float *fp = (float *)(m + page) - 1;
  *fp = 2.5f;
  ASSERT_DBL(1.5, op_fsub(fp, 4)); ASSERT(1, op_flt(fp, 3)); ASSERT(0, op_flt(fp, 2));
  ASSERT(0, op_fgt(fp, 3)); ASSERT(1, op_fgt(fp, 2)); ASSERT_DBL(1.25, op_fdiv(fp, 2));
  struct List end = {0, 0}, l2 = {&end, 5}, l1 = {&l2, 2}, head = {&l1, 0};
  ASSERT(11, walk(&head, &end)); ASSERT(0, walk(&l2, &end));

  static struct B s[2], d[2];
  for (unsigned i = 0; i < sizeof s; i++)
    ((char *)s)[i] = (char)(i * 7 + 1);
  copies(d, s);
  long sum = 0;
  for (unsigned i = 0; i < sizeof s; i++)
    sum = sum * 31 + ((unsigned char *)s)[i] * 3 + ((unsigned char *)d)[i];
  long want = 0;
  static unsigned char ws[sizeof s], wd[sizeof s];
  for (unsigned i = 0; i < sizeof s; i++)
    ws[i] = wd[i] = (unsigned char)(i * 7 + 1);
  for (volatile unsigned i = 0; i < 24; i++)
    ws[16 + i] = 0;
  for (volatile unsigned i = 0; i < 17; i++)
    ws[40 + i] = wd[24 + i];
  for (unsigned i = 0; i < sizeof s; i++)
    want = want * 31 + ws[i] * 3 + wd[i];
  ASSERT(want, sum);

  double p[8] = {1, 2, -3, 4, 0.5, -2, 1.5, 3};
  ASSERT_DBL(-0x1.e25b6f38acadcp+46, doubles(p, 4));
  printf("OK\n");
  return 0;
}
