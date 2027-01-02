// An intrinsic in the condition of a loop, which the optimizer copies to the end
// of the loop: the copy has operands of its own.
// flags: -O2
#include <cstdio>
#if defined __x86_64__
#include <emmintrin.h>
typedef __m128i V;
static bool any(const V *v) { return _mm_movemask_epi8(*v) != 0; }
static V next(V v) { return _mm_add_epi32(v, _mm_set1_epi32(0x10000000)); }
static V make(int a, int b) { return _mm_setr_epi32(a, b, a, b); }
#else
#include <arm_neon.h>
typedef int32x4_t V;
static bool any(const V *v) { return vminvq_s32(*v) < 0; }
static V next(V v) { return vaddq_s32(v, vdupq_n_s32(0x10000000)); }
static V make(int a, int b) { int x[4] = {a, b, a, b}; return vld1q_s32(x); }
#endif

__attribute__((noinline)) int count(V *v) {
  int n = 0;
  while (any(v)) {
    *v = next(*v);
    n++;
  }
  return n;
}

int main() {
  V a = make(-0x50000000, 0), b = make(0, 0);
  printf("%d %d\n", count(&a), count(&b));
}
