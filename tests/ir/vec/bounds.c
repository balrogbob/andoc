/* Trip counts 0..17, a large trip count, unsigned and negative bounds, and
   the <, <=, != forms. The kernels read a source array, so the loops are
   element-wise (the counter itself is never stored). */
#include <stdio.h>
#include <stdint.h>

static int32_t src[100001];
static int64_t srcl[100001];

__attribute__((noinline)) int32_t lt(int32_t *a, int n) {
  for (int i = 0; i < n; i++) a[i] = src[i] * 3 + 1;
  return n > 0 ? a[n - 1] : -1;
}
__attribute__((noinline)) int32_t le(int32_t *a, int n) {
  for (int i = 0; i <= n; i++) a[i] = src[i] * 5 - 2;
  return a[n < 0 ? 0 : n];
}
__attribute__((noinline)) void ne_loop(int32_t *a, int n) {
  for (int i = 0; i != n; i++) a[i] = -src[i];
}
__attribute__((noinline)) void ult(uint32_t *a, unsigned n) {
  for (unsigned i = 0; i < n; i++) a[i] = (uint32_t)src[i] * 7u;
}
__attribute__((noinline)) void ule(uint32_t *a, unsigned n) {
  for (unsigned i = 0; i <= n; i++) a[i] = (uint32_t)src[i] ^ 9u;
}
__attribute__((noinline)) void ilong(int64_t *a, int64_t n) {
  for (int64_t i = 0; i < n; i++) a[i] = srcl[i] * 3 - 4;
}

static uint64_t ck(const void *p, int bytes) {
  const unsigned char *c = p;
  uint64_t s = 7;
  for (int i = 0; i < bytes; i++) s = s * 131u + c[i];
  return s;
}

static int32_t big[100001];
static uint32_t ubig[100001];

int main(void) {
  for (int i = 0; i < 100001; i++) {
    src[i] = i * 37 - 1000;
    srcl[i] = (int64_t)i * 1000003 - 17;
  }
  for (int n = 0; n <= 17; n++) {
    int32_t a[64];
    uint32_t u[64];
    int64_t l[64];
    for (int i = 0; i < 64; i++) { a[i] = -1; u[i] = 0; l[i] = 0; }
    printf("%d %d ", n, lt(a, n));
    printf("%d ", le(a, n));
    ne_loop(a, n);
    ult(u, (unsigned)n);
    ule(u, (unsigned)n);
    ilong(l, n);
    printf("%llu %llu %llu\n", (unsigned long long)ck(a, 64 * 4),
           (unsigned long long)ck(u, 64 * 4), (unsigned long long)ck(l, 64 * 8));
  }
  printf("big %d\n", lt(big, 100000));
  printf("bigle %d\n", le(big, 99999));
  printf("bigne %d\n", (ne_loop(big, 100000), big[99999]));
  printf("bigu %u\n", (ult(ubig, 100000u), ubig[99999]));
  printf("ck %llu\n", (unsigned long long)ck(big, sizeof big));
  {
    int32_t a[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    printf("neg %d\n", lt(a, -5));
    printf("negle %d\n", le(a, -3));
    ne_loop(a, 0);
    uint32_t u[8] = {0};
    ult(u, 0u);
    printf("u %u %d\n", u[0], a[0]);
  }
  return 0;
}
