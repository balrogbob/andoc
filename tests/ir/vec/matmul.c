/* Matmul in float, double and int: square n = 0..9, 17 and 64, rectangular
   shapes (some with a zero dimension), and c aliasing b. The j loop is the
   candidate for outer-loop vectorization; the k loop strides by n. Results
   must match -O0 exactly (no reassociation). */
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

/* Rectangular: c (m x p) = a (m x n) * b (n x p). */
__attribute__((noinline)) void mm_rect_d(int m, int n, int p, double *c, const double *a, const double *b) {
  for (int i = 0; i < m; i++)
    for (int j = 0; j < p; j++) {
      double s = 0;
      for (int k = 0; k < n; k++) s += a[i * n + k] * b[k * p + j];
      c[i * p + j] = s;
    }
}
__attribute__((noinline)) void mm_rect_i(int m, int n, int p, int32_t *c, const int32_t *a, const int32_t *b) {
  for (int i = 0; i < m; i++)
    for (int j = 0; j < p; j++) {
      int32_t s = 0;
      for (int k = 0; k < n; k++) s += a[i * n + k] * b[k * p + j];
      c[i * p + j] = s;
    }
}

static void test_rect(int m, int n, int p) {
  double *a = malloc(sizeof(double) * (m * n + 1)), *b = malloc(sizeof(double) * (n * p + 1));
  double *c = malloc(sizeof(double) * (m * p + 1));
  int32_t *ia = malloc(sizeof(int32_t) * (m * n + 1)), *ib = malloc(sizeof(int32_t) * (n * p + 1));
  int32_t *ic = malloc(sizeof(int32_t) * (m * p + 1));
  for (int i = 0; i < m * n; i++) { a[i] = i * 0.5 - 2; ia[i] = i * 5 - 11; }
  for (int i = 0; i < n * p; i++) { b[i] = 1.0 / (i + 2); ib[i] = 9 - i * 2; }
  mm_rect_d(m, n, p, c, a, b);
  mm_rect_i(m, n, p, ic, ia, ib);
  printf("rect m=%d n=%d p=%d d=%llu i=%llu\n", m, n, p,
         (unsigned long long)ckb(c, sizeof(double) * (m * p)),
         (unsigned long long)ckb(ic, sizeof(int32_t) * (m * p)));
  free(a); free(b); free(c); free(ia); free(ib); free(ic);
}

/* c is the same storage as b: the vectorizer must fall back to the scalar
   loop, so the result follows the sequential semantics. */
static void test_overlap(int n) {
  double *buf = malloc(sizeof(double) * (n * n + n + 1));
  for (int i = 0; i < n * n + n + 1; i++) buf[i] = (i % 7) * 0.25 - 0.5;
  mm_d(n, buf + n, buf, buf + n);
  printf("overlap n=%d d=%llu\n", n, (unsigned long long)ckb(buf, sizeof(double) * (n * n + n)));
  free(buf);
}

int main(void) {
  for (int n = 0; n <= 17; n += 1) {
    if (n > 9 && n != 17)
      continue;
    if (n == 0) {
      mm_d(0, NULL, NULL, NULL);
      mm_f(0, NULL, NULL, NULL);
      mm_i(0, NULL, NULL, NULL);
      printf("n=0 ok\n");
      continue;
    }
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
  test_rect(1, 1, 1);
  test_rect(3, 5, 2);
  test_rect(2, 7, 9);
  test_rect(9, 3, 17);
  test_rect(0, 4, 4);
  test_rect(4, 0, 4);
  test_rect(33, 17, 6);
  test_overlap(1);
  test_overlap(5);
  test_overlap(9);
  return 0;
}
