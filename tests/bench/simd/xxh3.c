/* xxh3.c - the inner loop of a hash like XXH3: 64 bits by lanes of 32. */
#include "bench.h"

#define N 16384
const char name[] = "xxh3";
const size_t work = N;
static unsigned char text[N];
static _Alignas(16) unsigned char secret[192];

void setup(void) {
  fill(text, N);
  fill(secret, sizeof secret);
}

#if X86
typedef __m128i vec;
static inline vec load(const void *p) { return _mm_loadu_si128((const __m128i *)p); }
static inline vec round1(vec acc, vec data, vec key) {
  vec mixed = _mm_xor_si128(data, key);
  vec product = _mm_mul_epu32(mixed, _mm_shuffle_epi32(mixed, _MM_SHUFFLE(0, 3, 0, 1)));
  return _mm_add_epi64(product, _mm_add_epi64(acc, _mm_shuffle_epi32(data, _MM_SHUFFLE(1, 0, 3, 2))));
}
static inline vec scramble(vec acc, vec key) {
  vec prime = _mm_set1_epi32((int)0x9E3779B1);
  vec v = _mm_xor_si128(_mm_xor_si128(acc, _mm_srli_epi64(acc, 47)), key);
  vec high = _mm_shuffle_epi32(v, _MM_SHUFFLE(0, 3, 0, 1));
  return _mm_add_epi64(_mm_mul_epu32(v, prime), _mm_slli_epi64(_mm_mul_epu32(high, prime), 32));
}
#elif ARM
typedef uint64x2_t vec;
static inline vec load(const void *p) { return vreinterpretq_u64_u8(vld1q_u8((const uint8_t *)p)); }
static inline vec round1(vec acc, vec data, vec key) {
  vec mixed = veorq_u64(data, key);
  uint32x2_t lo = vmovn_u64(mixed), hi = vshrn_n_u64(mixed, 32);
  return vmlal_u32(vaddq_u64(acc, vextq_u64(data, data, 1)), lo, hi);
}
static inline vec scramble(vec acc, vec key) {
  uint32x2_t prime = vdup_n_u32(0x9E3779B1);
  vec v = veorq_u64(veorq_u64(acc, vshrq_n_u64(acc, 47)), key);
  return vmlal_u32(vshlq_n_u64(vmull_u32(vshrn_n_u64(v, 32), prime), 32), vmovn_u64(v), prime);
}
#endif

uint64_t run(void) {
  vec acc[4];
  uint64_t out[8], sum = 0;
  for (int i = 0; i < 4; i++)
    acc[i] = load(secret + 16 * i);
  for (size_t block = 0; block < N; block += 1024) {
    for (size_t s = 0; s < 16; s++)
      for (int i = 0; i < 4; i++)
        acc[i] = round1(acc[i], load(text + block + 64 * s + 16 * i), load(secret + 8 * s + 16 * i));
    for (int i = 0; i < 4; i++)
      acc[i] = scramble(acc[i], load(secret + 128 + 16 * i));
  }
  memcpy(out, acc, sizeof out);
  for (int i = 0; i < 8; i++)
    sum = (sum ^ out[i]) * 0x9E3779B185EBCA87u;
  return sum;
}
