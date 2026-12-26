/* floats.c - dot product and y += a * x. */
#include "bench.h"

#define N 4096
const char name[] = "floats";
const size_t work = 2 * N;
static float x[N], y[N], z[N];

void setup(void) {
  for (int i = 0; i < N; i++) {
    x[i] = (float)(i % 17 - 8);
    y[i] = (float)(i % 5) / 4;
  }
}

#if X86
static float dot(const float *a, const float *b, size_t n) {
  __m128 s = _mm_setzero_ps(), t = s;
  for (size_t i = 0; i < n; i += 8) {
    s = _mm_add_ps(s, _mm_mul_ps(_mm_loadu_ps(a + i), _mm_loadu_ps(b + i)));
    t = _mm_add_ps(t, _mm_mul_ps(_mm_loadu_ps(a + i + 4), _mm_loadu_ps(b + i + 4)));
  }
  s = _mm_add_ps(s, t);
  s = _mm_add_ps(s, _mm_movehl_ps(s, s));
  return _mm_cvtss_f32(_mm_add_ss(s, _mm_shuffle_ps(s, s, 1)));
}
static void saxpy(float *d, float a, const float *p, const float *q, size_t n) {
  __m128 k = _mm_set1_ps(a);
  for (size_t i = 0; i < n; i += 4)
    _mm_storeu_ps(d + i, _mm_add_ps(_mm_mul_ps(k, _mm_loadu_ps(p + i)), _mm_loadu_ps(q + i)));
}
#elif ARM
static float dot(const float *a, const float *b, size_t n) {
  float32x4_t s = vdupq_n_f32(0), t = s;
  for (size_t i = 0; i < n; i += 8) {
    s = vaddq_f32(s, vmulq_f32(vld1q_f32(a + i), vld1q_f32(b + i)));
    t = vaddq_f32(t, vmulq_f32(vld1q_f32(a + i + 4), vld1q_f32(b + i + 4)));
  }
  return vaddvq_f32(vaddq_f32(s, t));
}
static void saxpy(float *d, float a, const float *p, const float *q, size_t n) {
  float32x4_t k = vdupq_n_f32(a);
  for (size_t i = 0; i < n; i += 4)
    vst1q_f32(d + i, vaddq_f32(vmulq_f32(k, vld1q_f32(p + i)), vld1q_f32(q + i)));
}
#endif

uint64_t run(void) {
  saxpy(z, 0.5f, x, y, N);
  double r = dot(z, x, N);
  uint64_t bits;
  memcpy(&bits, &r, 8);
  return bits;
}
