/* shaintrin.h - SHA-1 and SHA-256. */
#ifndef _SHAINTRIN_H_INCLUDED
#define _SHAINTRIN_H_INCLUDED
#include <emmintrin.h>

__x86_fn __m128i _mm_sha1msg1_epu32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}sha1msg1 %2, %0", __a, __b); }
__x86_fn __m128i _mm_sha1msg2_epu32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}sha1msg2 %2, %0", __a, __b); }
__x86_fn __m128i _mm_sha1nexte_epu32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}sha1nexte %2, %0", __a, __b); }
#define _mm_sha1rnds4_epu32(a, b, n) __builtin_andoc_insn(__m128i, "{m}sha1rnds4 %3, %2, %0", (__m128i)(a), (__m128i)(b), (n))
__x86_fn __m128i _mm_sha256msg1_epu32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}sha256msg1 %2, %0", __a, __b); }
__x86_fn __m128i _mm_sha256msg2_epu32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}sha256msg2 %2, %0", __a, __b); }
/* The two words of the round are in xmm0. */
__x86_fn __m128i _mm_sha256rnds2_epu32(__m128i __a, __m128i __b, __m128i __k) {
  __asm__("sha256rnds2 %%xmm0, %1, %0" : "+x"(__a) : "x"(__b), "Yz"(__k));
  return __a;
}

#endif
