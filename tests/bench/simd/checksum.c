/* checksum.c - Adler-32 with sums of bytes, and CRC-32C with its instruction. */
#include "bench.h"

#define N 16384
const char name[] = "checksum";
const size_t work = 2 * N;
static unsigned char text[N];

void setup(void) { fill(text, N); }

#if X86
static uint32_t adler(const unsigned char *p, size_t n) {
  const __m128i weights = _mm_setr_epi8(16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1);
  const __m128i ones = _mm_set1_epi16(1), zero = _mm_setzero_si128();
  uint32_t a = 1, b = 0;
  while (n) {
    size_t part = n < 4096 ? n : 4096;
    __m128i va = _mm_cvtsi32_si128((int)a), vb = _mm_cvtsi32_si128((int)b), before = zero;
    for (size_t i = 0; i < part; i += 16) {
      __m128i v = _mm_loadu_si128((const __m128i *)(p + i));
      before = _mm_add_epi32(before, va);
      va = _mm_add_epi32(va, _mm_sad_epu8(v, zero));
      vb = _mm_add_epi32(vb, _mm_madd_epi16(_mm_maddubs_epi16(v, weights), ones));
    }
    vb = _mm_add_epi32(vb, _mm_slli_epi32(before, 4));
    va = _mm_add_epi32(va, _mm_srli_si128(va, 8));
    vb = _mm_add_epi32(vb, _mm_srli_si128(vb, 8));
    vb = _mm_add_epi32(vb, _mm_srli_si128(vb, 4));
    a = (uint32_t)_mm_cvtsi128_si32(va) % 65521;
    b = (uint32_t)_mm_cvtsi128_si32(vb) % 65521;
    p += part;
    n -= part;
  }
  return b << 16 | a;
}
static uint32_t crc(const unsigned char *p, size_t n) {
  uint64_t c = 0xffffffff, v;
  for (size_t i = 0; i < n; i += 8) {
    memcpy(&v, p + i, 8);
    c = _mm_crc32_u64(c, v);
  }
  return ~(uint32_t)c;
}
#elif ARM
#include <arm_acle.h>
static uint32_t adler(const unsigned char *p, size_t n) {
  static const uint16_t w[] = {16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1};
  const uint8x16_t weights = vcombine_u8(vmovn_u16(vld1q_u16(w)), vmovn_u16(vld1q_u16(w + 8)));
  uint32_t a = 1, b = 0;
  while (n) {
    size_t part = n < 4096 ? n : 4096;
    uint32x4_t va = vsetq_lane_u32(a, vdupq_n_u32(0), 0), vb = vsetq_lane_u32(b, vdupq_n_u32(0), 0), before = vdupq_n_u32(0);
    for (size_t i = 0; i < part; i += 16) {
      uint8x16_t v = vld1q_u8(p + i);
      before = vaddq_u32(before, va);
      va = vpadalq_u16(va, vpaddlq_u8(v));
      vb = vpadalq_u16(vb, vmull_u8(vget_low_u8(v), vget_low_u8(weights)));
      vb = vpadalq_u16(vb, vmull_high_u8(v, weights));
    }
    a = vaddvq_u32(va) % 65521;
    b = vaddvq_u32(vaddq_u32(vb, vshlq_n_u32(before, 4))) % 65521;
    p += part;
    n -= part;
  }
  return b << 16 | a;
}
static uint32_t crc(const unsigned char *p, size_t n) {
  uint32_t c = 0xffffffff;
  uint64_t v;
  for (size_t i = 0; i < n; i += 8) {
    memcpy(&v, p + i, 8);
    c = __crc32cd(c, v);
  }
  return ~c;
}
#endif

uint64_t run(void) { return (uint64_t)adler(text, N) << 32 | crc(text, N); }
