/* find.c - looks for a byte, 16 at a time, and for the end of a string. */
#include "bench.h"

#define N 16384
const char name[] = "find";
const size_t work = 2 * N;
static unsigned char text[N + 64];

void setup(void) {
  fill(text, N);
  for (int i = 0; i < N; i++)
    text[i] = (unsigned char)(text[i] % 100 + 1);
  for (int i = 200; i < N; i += 217)
    text[i] = 200;
  text[N - 1] = 0;
}

#if X86
static size_t find(const unsigned char *p, size_t at, size_t n, int c) {
  __m128i want = _mm_set1_epi8((char)c);
  for (; at < n; at += 16) {
    __m128i v = _mm_loadu_si128((const __m128i *)(p + at));
    int m = _mm_movemask_epi8(_mm_cmpeq_epi8(v, want));
    if (m)
      return at + (size_t)__builtin_ctz((unsigned)m);
  }
  return n;
}

static size_t length(const unsigned char *p) {
  const unsigned char *s = p;
  __m128i zero = _mm_setzero_si128();
  for (;; s += 64) {
    __m128i a = _mm_loadu_si128((const __m128i *)s), b = _mm_loadu_si128((const __m128i *)(s + 16));
    __m128i c = _mm_loadu_si128((const __m128i *)(s + 32)), d = _mm_loadu_si128((const __m128i *)(s + 48));
    __m128i m = _mm_min_epu8(_mm_min_epu8(a, b), _mm_min_epu8(c, d));
    if (_mm_movemask_epi8(_mm_cmpeq_epi8(m, zero)))
      return (size_t)(s - p) + strlen((const char *)s);
  }
}
#elif ARM
static size_t find(const unsigned char *p, size_t at, size_t n, int c) {
  uint8x16_t want = vdupq_n_u8((uint8_t)c);
  for (; at < n; at += 16) {
    uint8x16_t m = vceqq_u8(vld1q_u8(p + at), want);
    uint64_t bits = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(m), 4)), 0);
    if (bits)
      return at + (size_t)__builtin_ctzll(bits) / 4;
  }
  return n;
}

static size_t length(const unsigned char *p) {
  const unsigned char *s = p;
  for (;; s += 64) {
    uint8x16x4_t v = vld1q_u8_x4(s);
    if (!vminvq_u8(vminq_u8(vminq_u8(v.val[0], v.val[1]), vminq_u8(v.val[2], v.val[3]))))
      return (size_t)(s - p) + strlen((const char *)s);
  }
}
#endif

uint64_t run(void) {
  uint64_t sum = 0;
  for (size_t i = find(text, 0, N, 200); i < N; i = find(text, i + 1, N, 200))
    sum = sum * 31 + i;
  return sum + length(text);
}
