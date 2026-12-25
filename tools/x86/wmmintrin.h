/* wmmintrin.h - AES and carry-less multiplication. */
#ifndef _WMMINTRIN_H_INCLUDED
#define _WMMINTRIN_H_INCLUDED
#include <emmintrin.h>

__x86_fn __m128i _mm_aesenc_si128(__m128i __a, __m128i __k) { return __builtin_andoc_insn(__m128i, "{m}aesenc %2, %0", __a, __k); }
__x86_fn __m128i _mm_aesenclast_si128(__m128i __a, __m128i __k) { return __builtin_andoc_insn(__m128i, "{m}aesenclast %2, %0", __a, __k); }
__x86_fn __m128i _mm_aesdec_si128(__m128i __a, __m128i __k) { return __builtin_andoc_insn(__m128i, "{m}aesdec %2, %0", __a, __k); }
__x86_fn __m128i _mm_aesdeclast_si128(__m128i __a, __m128i __k) { return __builtin_andoc_insn(__m128i, "{m}aesdeclast %2, %0", __a, __k); }
__x86_fn __m128i _mm_aesimc_si128(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m}aesimc %1, %0", __a); }
#define _mm_aeskeygenassist_si128(a, n) __builtin_andoc_insn(__m128i, "{m}aeskeygenassist %2, %1, %0", (__m128i)(a), (n))
#define _mm_clmulepi64_si128(a, b, n) __builtin_andoc_insn(__m128i, "{m}pclmulqdq %3, %2, %0", (__m128i)(a), (__m128i)(b), (n))

#endif
