/* tmmintrin.h - SSSE3. */
#ifndef _TMMINTRIN_H_INCLUDED
#define _TMMINTRIN_H_INCLUDED
#include <pmmintrin.h>

__x86_fn __m128i _mm_hadd_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}phaddw %2, %0", __a, __b); }
__x86_fn __m128i _mm_hadd_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}phaddd %2, %0", __a, __b); }
__x86_fn __m128i _mm_hadds_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}phaddsw %2, %0", __a, __b); }
__x86_fn __m128i _mm_hsub_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}phsubw %2, %0", __a, __b); }
__x86_fn __m128i _mm_hsub_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}phsubd %2, %0", __a, __b); }
__x86_fn __m128i _mm_hsubs_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}phsubsw %2, %0", __a, __b); }
__x86_fn __m128i _mm_maddubs_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmaddubsw %2, %0", __a, __b); }
__x86_fn __m128i _mm_mulhrs_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmulhrsw %2, %0", __a, __b); }
__x86_fn __m128i _mm_shuffle_epi8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pshufb %2, %0", __a, __b); }
__x86_fn __m128i _mm_sign_epi8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psignb %2, %0", __a, __b); }
__x86_fn __m128i _mm_sign_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psignw %2, %0", __a, __b); }
__x86_fn __m128i _mm_sign_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psignd %2, %0", __a, __b); }
__x86_fn __m128i _mm_abs_epi8(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m}pabsb %1, %0", __a); }
__x86_fn __m128i _mm_abs_epi16(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m}pabsw %1, %0", __a); }
__x86_fn __m128i _mm_abs_epi32(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m}pabsd %1, %0", __a); }
#define _mm_alignr_epi8(a, b, n) __builtin_andoc_insn(__m128i, "{m}palignr %3, %2, %0", (__m128i)(a), (__m128i)(b), (n))

/* With vectors of 64 bits, in xmm registers. */
__x86_fn __m64 _mm_hadd_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; phaddw %0, %0", __a, __b); }
__x86_fn __m64 _mm_hadd_pi32(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; phaddd %0, %0", __a, __b); }
__x86_fn __m64 _mm_hadds_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; phaddsw %0, %0", __a, __b); }
__x86_fn __m64 _mm_hsub_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; phsubw %0, %0", __a, __b); }
__x86_fn __m64 _mm_hsub_pi32(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; phsubd %0, %0", __a, __b); }
__x86_fn __m64 _mm_hsubs_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; phsubsw %0, %0", __a, __b); }
__x86_fn __m64 _mm_maddubs_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pmaddubsw %2, %0", __a, __b); }
__x86_fn __m64 _mm_mulhrs_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pmulhrsw %2, %0", __a, __b); }
__x86_fn __m64 _mm_sign_pi8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "psignb %2, %0", __a, __b); }
__x86_fn __m64 _mm_sign_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "psignw %2, %0", __a, __b); }
__x86_fn __m64 _mm_sign_pi32(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "psignd %2, %0", __a, __b); }
__x86_fn __m64 _mm_abs_pi8(__m64 __a) { return __builtin_andoc_insn(__m64, "pabsb %1, %0", __a); }
__x86_fn __m64 _mm_abs_pi16(__m64 __a) { return __builtin_andoc_insn(__m64, "pabsw %1, %0", __a); }
__x86_fn __m64 _mm_abs_pi32(__m64 __a) { return __builtin_andoc_insn(__m64, "pabsd %1, %0", __a); }
/* Bit 3 of an index would reach the upper half of the register. */
__x86_fn __m64 _mm_shuffle_pi8(__m64 __a, __m64 __b) {
  return __builtin_andoc_insn(__m64, "pshufb %2, %0", __a, __b & (__m64)0x8787878787878787);
}
#define _mm_alignr_pi8(a, b, n) \
  __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; psrldq %3, %0", (__m64)(b), (__m64)(a), (n))

#endif
