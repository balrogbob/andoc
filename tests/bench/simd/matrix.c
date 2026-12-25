/* matrix.c - products of 4x4 matrices, as in graphics. */
#include "bench.h"

#define N 128
const char name[] = "matrix";
const size_t work = N;
static _Alignas(16) float m[N][16], t[16];

void setup(void) {
  for (int i = 0; i < N; i++)
    for (int k = 0; k < 16; k++)
      m[i][k] = (float)((i * 7 + k * 3) % 5 - 2) / 4 + (k % 5 == 0);
}

#if X86
static void product(float *restrict r, const float *a, const float *b) {
  __m128 a0 = _mm_load_ps(a), a1 = _mm_load_ps(a + 4), a2 = _mm_load_ps(a + 8), a3 = _mm_load_ps(a + 12);
  for (int i = 0; i < 16; i += 4) {
    __m128 v = _mm_mul_ps(a0, _mm_set1_ps(b[i]));
    v = _mm_add_ps(v, _mm_mul_ps(a1, _mm_set1_ps(b[i + 1])));
    v = _mm_add_ps(v, _mm_mul_ps(a2, _mm_set1_ps(b[i + 2])));
    v = _mm_add_ps(v, _mm_mul_ps(a3, _mm_set1_ps(b[i + 3])));
    _mm_store_ps(r + i, v);
  }
}
#elif ARM
static void product(float *restrict r, const float *a, const float *b) {
  float32x4_t a0 = vld1q_f32(a), a1 = vld1q_f32(a + 4), a2 = vld1q_f32(a + 8), a3 = vld1q_f32(a + 12);
  for (int i = 0; i < 16; i += 4) {
    float32x4_t v = vmulq_n_f32(a0, b[i]);
    v = vaddq_f32(v, vmulq_n_f32(a1, b[i + 1]));
    v = vaddq_f32(v, vmulq_n_f32(a2, b[i + 2]));
    v = vaddq_f32(v, vmulq_n_f32(a3, b[i + 3]));
    vst1q_f32(r + i, v);
  }
}
#endif

uint64_t run(void) {
  uint64_t sum = 0;
  uint32_t v;
  for (int i = 0; i + 1 < N; i++) {
    product(t, m[i], m[i + 1]);
    memcpy(&v, t + i % 16, 4);
    sum = sum * 31 + v;
  }
  return sum;
}
