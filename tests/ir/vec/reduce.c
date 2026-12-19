/* Reductions: integer sums and xor/and/or are exact in any order and always
   vectorizable. The fp sum is refused without -ffast-math (the additions are
   not reassociated); with -ffast-math the inputs are small integers, so every
   partial sum is exact and the order does not matter. */
#include <stdio.h>
#include <stdint.h>

__attribute__((noinline)) int32_t sum_i(const int32_t *a, int n) {
  int32_t s = 0;
  for (int i = 0; i < n; i++) s += a[i];
  return s;
}
__attribute__((noinline)) uint32_t xor_u(const uint32_t *a, int n) {
  uint32_t s = 0x1234u;
  for (int i = 0; i < n; i++) s ^= a[i] * 3u;
  return s;
}
__attribute__((noinline)) int64_t sum_l(const int64_t *a, int n) {
  int64_t s = 5;
  for (int i = 0; i < n; i++) s += a[i];
  return s;
}
__attribute__((noinline)) int32_t and_i(const int32_t *a, int n) {
  int32_t s = -1;
  for (int i = 0; i < n; i++) s &= a[i] | 0x0f0;
  return s;
}
__attribute__((noinline)) int32_t or_i(const int32_t *a, int n) {
  int32_t s = 0;
  for (int i = 0; i < n; i++) s |= a[i] << 1;
  return s;
}
__attribute__((noinline)) double sum_d(const double *a, int n) {
  double s = 0.5;
  for (int i = 0; i < n; i++) s += a[i];
  return s;
}
__attribute__((noinline)) float sum_f(const float *a, int n) {
  float s = 0.0f;
  for (int i = 0; i < n; i++) s += a[i];
  return s;
}

int main(void) {
  int32_t a[40]; uint32_t u[40]; int64_t l[40]; double d[40]; float f[40];
  for (int i = 0; i < 40; i++) {
    a[i] = i * 13 - 200; u[i] = (uint32_t)i * 2654435761u; l[i] = (int64_t)i * 100001 - 9;
    d[i] = (double)(i % 7 - 3); f[i] = (float)(i % 5);
  }
  for (int n = 0; n <= 40; n++)
    printf("%d %d %u %lld %d %d %.17g %.9g\n", n, sum_i(a, n), xor_u(u, n),
           (long long)sum_l(l, n), and_i(a, n), or_i(a, n), sum_d(d, n), sum_f(f, n));
  return 0;
}
