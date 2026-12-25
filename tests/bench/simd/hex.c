/* hex.c - bytes to hexadecimal digits and back, with a table in a register. */
#include "bench.h"

#define N 8192
const char name[] = "hex";
const size_t work = 3 * N;
static unsigned char bytes[N], back[N];
static char text[2 * N];

void setup(void) { fill(bytes, N); }

#if X86
static void encode(char *d, const unsigned char *s, size_t n) {
  const __m128i digits = _mm_setr_epi8('0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f');
  const __m128i low = _mm_set1_epi8(15);
  for (size_t i = 0; i < n; i += 16) {
    __m128i v = _mm_loadu_si128((const __m128i *)(s + i));
    __m128i h = _mm_shuffle_epi8(digits, _mm_and_si128(_mm_srli_epi16(v, 4), low));
    __m128i l = _mm_shuffle_epi8(digits, _mm_and_si128(v, low));
    _mm_storeu_si128((__m128i *)(d + 2 * i), _mm_unpacklo_epi8(h, l));
    _mm_storeu_si128((__m128i *)(d + 2 * i + 16), _mm_unpackhi_epi8(h, l));
  }
}
static inline __m128i values(__m128i v) {
  __m128i letter = _mm_cmpgt_epi8(v, _mm_set1_epi8('9'));
  return _mm_add_epi8(_mm_and_si128(v, _mm_set1_epi8(15)), _mm_and_si128(letter, _mm_set1_epi8(9)));
}
static void decode(unsigned char *d, const char *s, size_t n) {
  const __m128i weights = _mm_set1_epi16(0x0110);
  for (size_t i = 0; i < n; i += 16) {
    __m128i a = _mm_maddubs_epi16(values(_mm_loadu_si128((const __m128i *)(s + 2 * i))), weights);
    __m128i b = _mm_maddubs_epi16(values(_mm_loadu_si128((const __m128i *)(s + 2 * i + 16))), weights);
    _mm_storeu_si128((__m128i *)(d + i), _mm_packus_epi16(a, b));
  }
}
#elif ARM
static void encode(char *d, const unsigned char *s, size_t n) {
  const uint8x16_t digits = vld1q_u8((const uint8_t *)"0123456789abcdef");
  for (size_t i = 0; i < n; i += 16) {
    uint8x16_t v = vld1q_u8(s + i);
    uint8x16x2_t r = {{vqtbl1q_u8(digits, vshrq_n_u8(v, 4)), vqtbl1q_u8(digits, vandq_u8(v, vdupq_n_u8(15)))}};
    vst2q_u8((uint8_t *)d + 2 * i, r);
  }
}
static inline uint8x16_t values(uint8x16_t v) {
  uint8x16_t letter = vcgtq_u8(v, vdupq_n_u8('9'));
  return vaddq_u8(vandq_u8(v, vdupq_n_u8(15)), vandq_u8(letter, vdupq_n_u8(9)));
}
static void decode(unsigned char *d, const char *s, size_t n) {
  for (size_t i = 0; i < n; i += 16) {
    uint8x16x2_t v = vld2q_u8((const uint8_t *)s + 2 * i);
    vst1q_u8(d + i, vsliq_n_u8(values(v.val[1]), values(v.val[0]), 4));
  }
}
#endif

uint64_t run(void) {
  uint64_t sum = 0, v;
  encode(text, bytes, N);
  decode(back, text, N);
  for (size_t i = 0; i < N; i += 512) {
    memcpy(&v, back + i, 8);
    sum = sum * 31 + v;
    memcpy(&v, text + i, 8);
    sum ^= v;
  }
  return memcmp(back, bytes, N) ? 0 : sum;
}
