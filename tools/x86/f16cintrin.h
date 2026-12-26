/* f16cintrin.h - F16C: half precision, to and from float. */
#ifndef _F16CINTRIN_H_INCLUDED
#define _F16CINTRIN_H_INCLUDED
#include <avxintrin.h>

__f16c_fn __m128 _mm_cvtph_ps(__m128i __a) { return __builtin_andoc_insn(__m128, "{m8}vcvtph2ps %1, %0", __a); }
__f16c_fn __m256 _mm256_cvtph_ps(__m128i __a) { return __builtin_andoc_insn(__m256, "{mu}vcvtph2ps %1, %0", __a); }
#define _mm_cvtps_ph(a, n) __builtin_andoc_insn(__m128i, "vcvtps2ph %2, %1, %0", (__m128)(a), (n))
#define _mm256_cvtps_ph(a, n) __builtin_andoc_insn(__m128i, "vcvtps2ph %2, %1, %0", (__m256)(a), (n))
__f16c_fn float _cvtsh_ss(unsigned short __a) { return _mm_cvtph_ps(_mm_cvtsi32_si128(__a))[0]; }
#define _cvtss_sh(a, n) ((unsigned short)_mm_cvtsi128_si32(_mm_cvtps_ph(_mm_set_ss(a), n)))

#endif
