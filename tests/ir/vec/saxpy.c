/* saxpy-like loops over float, double and int: each element is a function of
   the same index in the sources, so vectorizing must not change any value. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

__attribute__((noinline)) void saxpy_f(float *restrict y, const float *restrict x, float a, int n) {
  for (int i = 0; i < n; i++) y[i] = a * x[i] + y[i];
}
__attribute__((noinline)) void saxpy_d(double *restrict y, const double *restrict x, double a, int n) {
  for (int i = 0; i < n; i++) y[i] = a * x[i] + y[i];
}
__attribute__((noinline)) void add_i(int32_t *restrict y, const int32_t *restrict x, int n) {
  for (int i = 0; i < n; i++) y[i] = (x[i] + 7) * 3 - (y[i] >> 1) + (x[i] << 2);
}
__attribute__((noinline)) void add_l(int64_t *restrict y, const int64_t *restrict x, int64_t k, int n) {
  for (int i = 0; i < n; i++) y[i] = (x[i] ^ k) + y[i] - 5;
}
__attribute__((noinline)) void scale_d(double *y, int n) {
  for (int i = 0; i < n; i++) y[i] = y[i] / 4.0 + 1.5;
}

#define N 40
__attribute__((noinline)) uint32_t hash_f(const float *p, int n) {
  uint32_t s = 0;
  for (int i = 0; i < n; i++) { uint32_t b; memcpy(&b, &p[i], 4); s = s * 31u + b; }
  return s;
}
__attribute__((noinline)) uint64_t hash_d(const double *p, int n) {
  uint64_t s = 0;
  for (int i = 0; i < n; i++) { uint64_t b; memcpy(&b, &p[i], 8); s = s * 31u + b; }
  return s;
}

int main(void) {
  float xf[N], yf[N];
  double xd[N], yd[N];
  int32_t xi[N], yi[N];
  int64_t xl[N], yl[N];
  for (int i = 0; i < N; i++) {
    xf[i] = i * 0.25f - 3.0f; yf[i] = 1.0f + i * 0.5f;
    xd[i] = i * 0.125 - 2.0;  yd[i] = 0.5 * i;
    xi[i] = i * 37 - 500;     yi[i] = 1000 - i * 11;
    xl[i] = (int64_t)i * 1000003 - 17; yl[i] = (int64_t)i * 77;
  }
  for (int n = 0; n <= 17; n++) {
    float f[N]; double d[N]; int32_t w[N]; int64_t l[N];
    for (int i = 0; i < N; i++) { f[i] = yf[i]; d[i] = yd[i]; w[i] = yi[i]; l[i] = yl[i]; }
    saxpy_f(f, xf, 2.5f, n);
    saxpy_d(d, xd, -1.25, n);
    add_i(w, xi, n);
    add_l(l, xl, 0x5555, n);
    scale_d(d, n);
    printf("n=%d f=%08x d=%016llx w=%08x l=%016llx\n", n, hash_f(f, N),
           (unsigned long long)hash_d(d, N), (unsigned)hash_f((const float *)w, N * 4 / 4),
           (unsigned long long)l[N - 1]);
  }
  return 0;
}
