/* Loops the cost model may refuse (the output must be the same either way):
   - pressure: twelve loads are live together before they are combined
     (more live V128 values than the registers hold; refused everywhere);
   - an I64 arithmetic shift right (SSE2 emulates it; refused on x86_64 only);
   - an I32 multiply (vectorized on both targets; mul-by-3 measured faster
     than scalar on x86_64 even with the emulated lane multiply). */
#include <stdio.h>
#include <stdint.h>

__attribute__((noinline)) void wide_sum(int32_t *restrict y, const int32_t *restrict x0,
                                       const int32_t *restrict x1, const int32_t *restrict x2,
                                       const int32_t *restrict x3, const int32_t *restrict x4,
                                       const int32_t *restrict x5, const int32_t *restrict x6,
                                       const int32_t *restrict x7, const int32_t *restrict x8,
                                       const int32_t *restrict x9, const int32_t *restrict x10,
                                       const int32_t *restrict x11, int n) {
  for (int i = 0; i < n; i++) {
    int32_t a0 = x0[i], a1 = x1[i], a2 = x2[i], a3 = x3[i], a4 = x4[i], a5 = x5[i];
    int32_t a6 = x6[i], a7 = x7[i], a8 = x8[i], a9 = x9[i], a10 = x10[i], a11 = x11[i];
    y[i] = a0 + a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8 + a9 + a10 + a11;
  }
}
__attribute__((noinline)) void mul_only(int32_t *restrict y, const int32_t *restrict x, int n) {
  for (int i = 0; i < n; i++) y[i] = x[i] * 3;
}
__attribute__((noinline)) void mul_with_work(int32_t *restrict y, const int32_t *restrict x, int n) {
  for (int i = 0; i < n; i++) y[i] = (x[i] + 1) * (x[i] ^ 5) + (x[i] & 7);
}
__attribute__((noinline)) void sar_l(int64_t *restrict y, const int64_t *restrict x, int n) {
  for (int i = 0; i < n; i++) y[i] = x[i] >> 3;
}

#define N 37
int main(void) {
  int32_t x[12][N], y[N], z[N];
  int64_t lx[N], ly[N];
  for (int k = 0; k < 12; k++)
    for (int i = 0; i < N; i++) x[k][i] = (int32_t)(k * 1000 + i * 37 - 500);
  for (int i = 0; i < N; i++) {
    lx[i] = (int64_t)i * 0x123456789LL - 0x7000000000LL;
    ly[i] = 0;
  }
  wide_sum(y, x[0], x[1], x[2], x[3], x[4], x[5], x[6], x[7], x[8], x[9], x[10], x[11], N);
  for (int i = 0; i < N; i++) printf("ws %d\n", y[i]);
  mul_only(z, x[0], N);
  for (int i = 0; i < N; i++) printf("m %d\n", z[i]);
  mul_with_work(z, x[1], N);
  for (int i = 0; i < N; i++) printf("mw %d\n", z[i]);
  sar_l(ly, lx, N);
  for (int i = 0; i < N; i++) printf("sar %lld\n", (long long)ly[i]);
  return 0;
}
