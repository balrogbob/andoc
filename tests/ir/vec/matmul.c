/* Matmul in float, double and int, n = 1..9 and 64. The inner loops are
   strided in k (not vectorized in this version); the j loop is an outer loop.
   Results must match -O0 exactly (no reassociation). */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

__attribute__((noinline)) void mm_d(int n, double *c, const double *a, const double *b) {
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++) {
      double s = 0;
      for (int k = 0; k < n; k++) s += a[i * n + k] * b[k * n + j];
      c[i * n + j] = s;
    }
}
__attribute__((noinline)) void mm_f(int n, float *c, const float *a, const float *b) {
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++) {
      float s = 0;
      for (int k = 0; k < n; k++) s += a[i * n + k] * b[k * n + j];
      c[i * n + j] = s;
    }
}
__attribute__((noinline)) void mm_i(int n, int32_t *c, const int32_t *a, const int32_t *b) {
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++) {
      int32_t s = 0;
      for (int k = 0; k < n; k++) s += a[i * n + k] * b[k * n + j];
      c[i * n + j] = s;
    }
}

static uint64_t ckb(const void *p, size_t bytes) {
  const unsigned char *c = p;
  uint64_t s = 3;
  for (size_t i = 0; i < bytes; i++) s = s * 257u + c[i];
  return s;
}

int main(void) {
  for (int n = 1; n <= 9; n += 1) {
    int sz = n * n;
    double *a = malloc(sizeof(double) * sz), *b = malloc(sizeof(double) * sz), *c = malloc(sizeof(double) * sz);
    float *fa = malloc(sizeof(float) * sz), *fb = malloc(sizeof(float) * sz), *fc = malloc(sizeof(float) * sz);
    int32_t *ia = malloc(sizeof(int32_t) * sz), *ib = malloc(sizeof(int32_t) * sz), *ic = malloc(sizeof(int32_t) * sz);
    for (int i = 0; i < sz; i++) {
      a[i] = i * 0.1 - 0.7; b[i] = 1.0 / (i + 3);
      fa[i] = i * 0.25f - 1.0f; fb[i] = 1.0f / (float)(i + 2);
      ia[i] = i * 7 - 19; ib[i] = 40 - i * 3;
    }
    mm_d(n, c, a, b); mm_f(n, fc, fa, fb); mm_i(n, ic, ia, ib);
    printf("n=%d d=%llu f=%llu i=%llu\n", n, (unsigned long long)ckb(c, sizeof(double) * sz),
           (unsigned long long)ckb(fc, sizeof(float) * sz), (unsigned long long)ckb(ic, sizeof(int32_t) * sz));
    free(a); free(b); free(c); free(fa); free(fb); free(fc); free(ia); free(ib); free(ic);
  }
  {
    int n = 64, sz = n * n;
    double *a = malloc(sizeof(double) * sz), *b = malloc(sizeof(double) * sz), *c = malloc(sizeof(double) * sz);
    for (int i = 0; i < sz; i++) { a[i] = (i % 13) * 0.5 - 3; b[i] = (i % 11) * 0.25 + 1; }
    mm_d(n, c, a, b);
    printf("n=64 d=%llu\n", (unsigned long long)ckb(c, sizeof(double) * sz));
    free(a); free(b); free(c);
  }
  return 0;
}
