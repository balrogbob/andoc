// AVX for some functions of a file: the target attribute, #pragma GCC target,
// __builtin_cpu_supports, and frames that have to be aligned to 32 bytes.
#ifndef __x86_64__
#include <stdio.h>
int main(void) { printf("OK\n"); return 0; }
#else
#include <immintrin.h>
#include <stdarg.h>
#include <stdint.h>
#include "test.h"

#define NOINLINE __attribute__((noinline))

#ifndef __AVX__
#define PLAIN 1
#endif

NOINLINE __attribute__((target("avx2,fma"))) static void add_fma(float *d, const float *s, int n) {
  for (int i = 0; i < n; i += 8)
    _mm256_storeu_ps(d + i, _mm256_fmadd_ps(_mm256_loadu_ps(s + i), _mm256_set1_ps(2), _mm256_loadu_ps(d + i)));
}
NOINLINE static void add_sse(float *d, const float *s, int n) {
  for (int i = 0; i < n; i += 4)
    _mm_storeu_ps(d + i, _mm_add_ps(_mm_mul_ps(_mm_loadu_ps(s + i), _mm_set1_ps(2)), _mm_loadu_ps(d + i)));
}

#pragma GCC push_options
#pragma GCC target("avx")
#ifndef __AVX__
#error "__AVX__ after the pragma"
#endif
static inline __m256d twice(__m256d x) { return x + x; }
NOINLINE static double pragma_avx(double x) { return twice(_mm256_set1_pd(x))[3]; }
#pragma GCC pop_options
#if defined PLAIN && defined __AVX__
#error "__AVX__ after pop_options"
#endif

#pragma GCC push_options
#pragma GCC target("avx2")
typedef int v8si __attribute__((vector_size(32)));
typedef struct { v8si v; } boxed;

static int sum(v8si v) { return v[0] + v[1] + v[2] + v[3] + v[4] + v[5] + v[6] + v[7]; }

// The callers' stack is aligned to 16 bytes only.
NOINLINE static int aligned(int n, v8si a, int *where) {
  v8si local = a * n, *p = &local;
  char *dyn = __builtin_alloca_with_align(n * 32, 256);
  _mm256_store_si256((__m256i *)dyn, (__m256i)local);
  v8si vla[n];
  char *plain = __builtin_alloca(n);
  *where = (uintptr_t)p % 32 | (uintptr_t)dyn % 32 | (uintptr_t)vla % 32 | (uintptr_t)plain % 32;
  return sum(*p) + sum(*(v8si *)dyn);
}
NOINLINE static int on_stack(v8si a, v8si b, v8si c, v8si d, v8si e, v8si f, v8si g, v8si h, int i, v8si x, boxed y, int j) {
  return sum(a + b + c + d + e + f + g + h) + 100 * i + sum(x - y.v) + j;
}
NOINLINE static int variable(int n, ...) {
  va_list ap;
  va_start(ap, n);
  int r = 0;
  while (n--) {
    r += sum(va_arg(ap, v8si)) * va_arg(ap, int);
    r += (int)va_arg(ap, double);
  }
  va_end(ap);
  return r;
}
NOINLINE static v8si recursive(int n, v8si a) {     // a is live across the call
  if (!n)
    return a;
  v8si r = recursive(n - 1, a + n);
  return r + a;
}
// Values over a call with SSE code, which must not see dirty upper halves.
NOINLINE static float mixed(float *d, const float *s) {
  __m256 a = _mm256_loadu_ps(d), b = _mm256_loadu_ps(s);
  add_sse(d, s, 8);
  __m256 c = _mm256_sub_ps(_mm256_loadu_ps(d), _mm256_add_ps(a, _mm256_add_ps(b, b)));
  return c[0] + c[7];
}
static void avx2(void) {
  v8si a = {1, 2, 3, 4, 5, 6, 7, 8}, b = a * 2;
  char odd[24];
  odd[0] = 0;
  int where;
  for (int n = 1; n < 4; n++) {
    ASSERT(72 * n, aligned(n, a, &where));
    ASSERT(0, where);
  }
  ASSERT(8 * 36 + 500 + 36 + 7, on_stack(a, a, a, a, a, a, a, a, 5, b, (boxed){a}, 7));
  ASSERT(36 * 3 + 1 + 72 * 5 + 2, variable(2, a, 3, 1.5, b, 5, 2.5));
  v8si r = recursive(3, a);
  ASSERT(4 * 1 + 3 + 5 + 6, r[0]);
  ASSERT(4 * 8 + 3 + 5 + 6, r[7]);
  float d[8] = {1, 2, 3, 4, 5, 6, 7, 8}, s[8] = {8, 7, 6, 5, 4, 3, 2, 1};
  ASSERT(0, (int)mixed(d, s));
}
#pragma GCC pop_options

int main(void) {
  __builtin_cpu_init();
  if (!__builtin_cpu_supports("avx2") || !__builtin_cpu_supports("fma")) {
    printf("OK\n");
    return 0;
  }
  float s[16], a[16], b[16];
  for (int i = 0; i < 16; i++)
    s[i] = i, a[i] = b[i] = i * .25f;
  add_fma(a, s, 16);
  add_sse(b, s, 16);
  for (int i = 0; i < 16; i++)
    ASSERT((int)(b[i] * 4), (int)(a[i] * 4));
  ASSERT(6, (int)pragma_avx(3));
  avx2();
  printf("OK\n");
  return 0;
}
#endif
