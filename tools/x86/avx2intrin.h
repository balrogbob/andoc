/* avx2intrin.h - AVX2: integers in vectors of 32 bytes, and gathering loads. */
#ifndef _AVX2INTRIN_H_INCLUDED
#define _AVX2INTRIN_H_INCLUDED
#include <avxintrin.h>

/* Arithmetic. */
__avx2_fn __m256i _mm256_add_epi8(__m256i __a, __m256i __b) { return (__m256i)((__v32qu)__a + (__v32qu)__b); }
__avx2_fn __m256i _mm256_add_epi16(__m256i __a, __m256i __b) { return (__m256i)((__v16hu)__a + (__v16hu)__b); }
__avx2_fn __m256i _mm256_add_epi32(__m256i __a, __m256i __b) { return (__m256i)((__v8su)__a + (__v8su)__b); }
__avx2_fn __m256i _mm256_add_epi64(__m256i __a, __m256i __b) { return (__m256i)((__v4du)__a + (__v4du)__b); }
__avx2_fn __m256i _mm256_sub_epi8(__m256i __a, __m256i __b) { return (__m256i)((__v32qu)__a - (__v32qu)__b); }
__avx2_fn __m256i _mm256_sub_epi16(__m256i __a, __m256i __b) { return (__m256i)((__v16hu)__a - (__v16hu)__b); }
__avx2_fn __m256i _mm256_sub_epi32(__m256i __a, __m256i __b) { return (__m256i)((__v8su)__a - (__v8su)__b); }
__avx2_fn __m256i _mm256_sub_epi64(__m256i __a, __m256i __b) { return (__m256i)((__v4du)__a - (__v4du)__b); }
__avx2_fn __m256i _mm256_mullo_epi16(__m256i __a, __m256i __b) { return (__m256i)((__v16hu)__a * (__v16hu)__b); }
__avx2_fn __m256i _mm256_mullo_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmulld %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_mul_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmuldq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_mul_epu32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmuludq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_mulhi_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmulhw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_mulhi_epu16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmulhuw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_mulhrs_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmulhrsw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_madd_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmaddwd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_maddubs_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmaddubsw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_adds_epi8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpaddsb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_adds_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpaddsw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_adds_epu8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpaddusb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_adds_epu16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpaddusw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_subs_epi8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsubsb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_subs_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsubsw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_subs_epu8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsubusb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_subs_epu16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsubusw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_hadd_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vphaddw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_hadd_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vphaddd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_hadds_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vphaddsw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_hsub_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vphsubw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_hsub_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vphsubd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_hsubs_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vphsubsw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_max_epi8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmaxsb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_max_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmaxsw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_max_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmaxsd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_max_epu8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmaxub %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_max_epu16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmaxuw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_max_epu32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpmaxud %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_min_epi8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpminsb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_min_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpminsw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_min_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpminsd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_min_epu8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpminub %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_min_epu16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpminuw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_min_epu32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpminud %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_avg_epu8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpavgb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_avg_epu16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpavgw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sad_epu8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsadbw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sign_epi8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsignb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sign_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsignw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sign_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsignd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_abs_epi8(__m256i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpabsb %1, %0", __a); }
__avx2_fn __m256i _mm256_abs_epi16(__m256i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpabsw %1, %0", __a); }
__avx2_fn __m256i _mm256_abs_epi32(__m256i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpabsd %1, %0", __a); }
#define _mm256_mpsadbw_epu8(a, b, n) __builtin_andoc_insn(__m256i, "{mu}vmpsadbw %3, %2, %1, %0", (__m256i)(a), (__m256i)(b), (n))
__avx2_fn __m256i _mm256_and_si256(__m256i __a, __m256i __b) { return __a & __b; }
__avx2_fn __m256i _mm256_andnot_si256(__m256i __a, __m256i __b) { return ~__a & __b; }
__avx2_fn __m256i _mm256_or_si256(__m256i __a, __m256i __b) { return __a | __b; }
__avx2_fn __m256i _mm256_xor_si256(__m256i __a, __m256i __b) { return __a ^ __b; }
__avx2_fn __m256i _mm256_cmpeq_epi8(__m256i __a, __m256i __b) { return (__m256i)((__v32qs)__a == (__v32qs)__b); }
__avx2_fn __m256i _mm256_cmpeq_epi16(__m256i __a, __m256i __b) { return (__m256i)((__v16hi)__a == (__v16hi)__b); }
__avx2_fn __m256i _mm256_cmpeq_epi32(__m256i __a, __m256i __b) { return (__m256i)((__v8si)__a == (__v8si)__b); }
__avx2_fn __m256i _mm256_cmpeq_epi64(__m256i __a, __m256i __b) { return (__m256i)((__v4di)__a == (__v4di)__b); }
__avx2_fn __m256i _mm256_cmpgt_epi8(__m256i __a, __m256i __b) { return (__m256i)((__v32qs)__a > (__v32qs)__b); }
__avx2_fn __m256i _mm256_cmpgt_epi16(__m256i __a, __m256i __b) { return (__m256i)((__v16hi)__a > (__v16hi)__b); }
__avx2_fn __m256i _mm256_cmpgt_epi32(__m256i __a, __m256i __b) { return (__m256i)((__v8si)__a > (__v8si)__b); }
__avx2_fn __m256i _mm256_cmpgt_epi64(__m256i __a, __m256i __b) { return (__m256i)((__v4di)__a > (__v4di)__b); }

/* Shifts. A count beyond the width gives 0, or the sign. */
__avx2_fn __m256i _mm256_sll_epi16(__m256i __a, __m128i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsllw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sll_epi32(__m256i __a, __m128i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpslld %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sll_epi64(__m256i __a, __m128i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsllq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_srl_epi16(__m256i __a, __m128i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsrlw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_srl_epi32(__m256i __a, __m128i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsrld %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_srl_epi64(__m256i __a, __m128i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsrlq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sra_epi16(__m256i __a, __m128i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsraw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sra_epi32(__m256i __a, __m128i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsrad %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_slli_epi16(__m256i __a, int __b) { return (unsigned)__b > 15 ? (__m256i){0} : (__m256i)((__v16hu)__a << __b); }
__avx2_fn __m256i _mm256_slli_epi32(__m256i __a, int __b) { return (unsigned)__b > 31 ? (__m256i){0} : (__m256i)((__v8su)__a << __b); }
__avx2_fn __m256i _mm256_slli_epi64(__m256i __a, int __b) { return (unsigned)__b > 63 ? (__m256i){0} : (__m256i)((__v4du)__a << __b); }
__avx2_fn __m256i _mm256_srli_epi16(__m256i __a, int __b) { return (unsigned)__b > 15 ? (__m256i){0} : (__m256i)((__v16hu)__a >> __b); }
__avx2_fn __m256i _mm256_srli_epi32(__m256i __a, int __b) { return (unsigned)__b > 31 ? (__m256i){0} : (__m256i)((__v8su)__a >> __b); }
__avx2_fn __m256i _mm256_srli_epi64(__m256i __a, int __b) { return (unsigned)__b > 63 ? (__m256i){0} : (__m256i)((__v4du)__a >> __b); }
__avx2_fn __m256i _mm256_srai_epi16(__m256i __a, int __b) { return (__m256i)((__v16hi)__a >> ((unsigned)__b > 15 ? 15 : __b)); }
__avx2_fn __m256i _mm256_srai_epi32(__m256i __a, int __b) { return (__m256i)((__v8si)__a >> ((unsigned)__b > 31 ? 31 : __b)); }
__avx2_fn __m256i _mm256_sllv_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsllvd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_sllv_epi64(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsllvq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_srlv_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsrlvd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_srlv_epi64(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsrlvq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_srav_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpsravd %2, %1, %0", __a, __b); }
__avx2_fn __m128i _mm_sllv_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{mu}vpsllvd %2, %1, %0", __a, __b); }
__avx2_fn __m128i _mm_sllv_epi64(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{mu}vpsllvq %2, %1, %0", __a, __b); }
__avx2_fn __m128i _mm_srlv_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{mu}vpsrlvd %2, %1, %0", __a, __b); }
__avx2_fn __m128i _mm_srlv_epi64(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{mu}vpsrlvq %2, %1, %0", __a, __b); }
__avx2_fn __m128i _mm_srav_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{mu}vpsravd %2, %1, %0", __a, __b); }
#define _mm256_slli_si256(a, n) __builtin_andoc_insn(__m256i, "vpslldq %2, %1, %0", (__m256i)(a), (n))
#define _mm256_srli_si256(a, n) __builtin_andoc_insn(__m256i, "vpsrldq %2, %1, %0", (__m256i)(a), (n))
#define _mm256_bslli_epi128 _mm256_slli_si256
#define _mm256_bsrli_epi128 _mm256_srli_si256

/* Shuffling, mostly in each half of its own. */
__avx2_fn __m256i _mm256_packs_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpacksswb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_packs_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpackssdw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_packus_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpackuswb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_packus_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpackusdw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_shuffle_epi8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpshufb %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_unpackhi_epi8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpunpckhbw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_unpackhi_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpunpckhwd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_unpackhi_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpunpckhdq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_unpackhi_epi64(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpunpckhqdq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_unpacklo_epi8(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpunpcklbw %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_unpacklo_epi16(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpunpcklwd %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_unpacklo_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpunpckldq %2, %1, %0", __a, __b); }
__avx2_fn __m256i _mm256_unpacklo_epi64(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "{mu}vpunpcklqdq %2, %1, %0", __a, __b); }
#define _mm256_alignr_epi8(a, b, n) __builtin_andoc_insn(__m256i, "{mu}vpalignr %3, %2, %1, %0", (__m256i)(a), (__m256i)(b), (n))
#define _mm256_blend_epi16(a, b, n) __builtin_andoc_insn(__m256i, "{mu}vpblendw %3, %2, %1, %0", (__m256i)(a), (__m256i)(b), (n))
#define _mm256_blend_epi32(a, b, n) __builtin_andoc_insn(__m256i, "{mu}vpblendd %3, %2, %1, %0", (__m256i)(a), (__m256i)(b), (n))
#define _mm_blend_epi32(a, b, n) __builtin_andoc_insn(__m128i, "{mu}vpblendd %3, %2, %1, %0", (__m128i)(a), (__m128i)(b), (n))
__avx2_fn __m256i _mm256_blendv_epi8(__m256i __a, __m256i __b, __m256i __c) { return __builtin_andoc_insn(__m256i, "vpblendvb %3, %2, %1, %0", __a, __b, __c); }
#define _mm256_shuffle_epi32(a, n) __builtin_andoc_insn(__m256i, "{mu}vpshufd %2, %1, %0", (__m256i)(a), (n))
#define _mm256_shufflehi_epi16(a, n) __builtin_andoc_insn(__m256i, "{mu}vpshufhw %2, %1, %0", (__m256i)(a), (n))
#define _mm256_shufflelo_epi16(a, n) __builtin_andoc_insn(__m256i, "{mu}vpshuflw %2, %1, %0", (__m256i)(a), (n))
#define _mm256_permute2x128_si256(a, b, n) __builtin_andoc_insn(__m256i, "{mu}vperm2i128 %3, %2, %1, %0", (__m256i)(a), (__m256i)(b), (n))
#define _mm256_permute4x64_epi64(a, n) __builtin_andoc_insn(__m256i, "{mu}vpermq %2, %1, %0", (__m256i)(a), (n))
#define _mm256_permute4x64_pd(a, n) __builtin_andoc_insn(__m256d, "{mu}vpermpd %2, %1, %0", (__m256d)(a), (n))
__avx2_fn __m256i _mm256_permutevar8x32_epi32(__m256i __a, __m256i __b) { return __builtin_andoc_insn(__m256i, "vpermd %1, %2, %0", __a, __b); }
__avx2_fn __m256 _mm256_permutevar8x32_ps(__m256 __a, __m256i __b) { return __builtin_andoc_insn(__m256, "vpermps %1, %2, %0", __a, __b); }
#define _mm256_extracti128_si256(a, n) __builtin_andoc_insn(__m128i, "vextracti128 %2, %1, %0", (__m256i)(a), (n))
#define _mm256_inserti128_si256(a, b, n) __builtin_andoc_insn(__m256i, "{mu}vinserti128 %3, %2, %1, %0", (__m256i)(a), (__m128i)(b), (n))
__avx2_fn __m256i _mm256_broadcastb_epi8(__m128i __a) { return __builtin_andoc_insn(__m256i, "vpbroadcastb %1, %0", __a); }
__avx2_fn __m128i _mm_broadcastb_epi8(__m128i __a) { return __builtin_andoc_insn(__m128i, "vpbroadcastb %1, %0", __a); }
__avx2_fn __m256i _mm256_broadcastw_epi16(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m2}vpbroadcastw %1, %0", __a); }
__avx2_fn __m128i _mm_broadcastw_epi16(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m2}vpbroadcastw %1, %0", __a); }
__avx2_fn __m256i _mm256_broadcastd_epi32(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m4}vpbroadcastd %1, %0", __a); }
__avx2_fn __m128i _mm_broadcastd_epi32(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m4}vpbroadcastd %1, %0", __a); }
__avx2_fn __m256i _mm256_broadcastq_epi64(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m8}vpbroadcastq %1, %0", __a); }
__avx2_fn __m128i _mm_broadcastq_epi64(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m8}vpbroadcastq %1, %0", __a); }
__avx2_fn __m128 _mm_broadcastss_ps(__m128 __a) { return __builtin_andoc_insn(__m128, "{m4}vbroadcastss %1, %0", __a); }
__avx2_fn __m256 _mm256_broadcastss_ps(__m128 __a) { return __builtin_andoc_insn(__m256, "{m4}vbroadcastss %1, %0", __a); }
__avx2_fn __m256d _mm256_broadcastsd_pd(__m128d __a) { return __builtin_andoc_insn(__m256d, "{m8}vbroadcastsd %1, %0", __a); }
#define _mm_broadcastsd_pd _mm_movedup_pd
__avx2_fn __m256i _mm256_broadcastsi128_si256(__m128i __a) { return __builtin_andoc_insn(__m256i, "vpermq $68, %t1, %0", __a); }
#define _mm_broadcastsi128_si256 _mm256_broadcastsi128_si256
__avx2_fn int _mm256_movemask_epi8(__m256i __a) { return __builtin_andoc_insn(int, "vpmovmskb %1, %0", __a); }

/* Longer lanes, with the sign or with zeros. */
__avx2_fn __m256i _mm256_cvtepi8_epi16(__m128i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpmovsxbw %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepi8_epi32(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m8}vpmovsxbd %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepi8_epi64(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m4}vpmovsxbq %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepi16_epi32(__m128i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpmovsxwd %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepi16_epi64(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m8}vpmovsxwq %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepi32_epi64(__m128i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpmovsxdq %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepu8_epi16(__m128i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpmovzxbw %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepu8_epi32(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m8}vpmovzxbd %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepu8_epi64(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m4}vpmovzxbq %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepu16_epi32(__m128i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpmovzxwd %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepu16_epi64(__m128i __a) { return __builtin_andoc_insn(__m256i, "{m8}vpmovzxwq %1, %0", __a); }
__avx2_fn __m256i _mm256_cvtepu32_epi64(__m128i __a) { return __builtin_andoc_insn(__m256i, "{mu}vpmovzxdq %1, %0", __a); }

/* Loads and stores of some lanes. */
__avx2_fn __m256i _mm256_stream_load_si256(const __m256i *__a) { return __builtin_andoc_load_insn(__m256i, "vmovntdqa %1, %0", *__a); }
__avx2_fn __m256i _mm256_maskload_epi32(const int *__a, __m256i __b) { return __builtin_andoc_load_insn(__m256i, "vpmaskmovd %1, %2, %0", *(const __m256i_u *)__a, __b); }
__avx2_fn void _mm256_maskstore_epi32(int *__a, __m256i __b, __m256i __c) { __asm__("vpmaskmovd %2, %1, %0" : "+m"(*(__m256i_u *)__a) : "x"(__b), "x"(__c)); }
__avx2_fn __m256i _mm256_maskload_epi64(const long long *__a, __m256i __b) { return __builtin_andoc_load_insn(__m256i, "vpmaskmovq %1, %2, %0", *(const __m256i_u *)__a, __b); }
__avx2_fn void _mm256_maskstore_epi64(long long *__a, __m256i __b, __m256i __c) { __asm__("vpmaskmovq %2, %1, %0" : "+m"(*(__m256i_u *)__a) : "x"(__b), "x"(__c)); }
__avx2_fn __m128i _mm_maskload_epi32(const int *__a, __m128i __b) { return __builtin_andoc_load_insn(__m128i, "vpmaskmovd %1, %2, %0", *(const __m128i_u *)__a, __b); }
__avx2_fn void _mm_maskstore_epi32(int *__a, __m128i __b, __m128i __c) { __asm__("vpmaskmovd %2, %1, %0" : "+m"(*(__m128i_u *)__a) : "x"(__b), "x"(__c)); }
__avx2_fn __m128i _mm_maskload_epi64(const long long *__a, __m128i __b) { return __builtin_andoc_load_insn(__m128i, "vpmaskmovq %1, %2, %0", *(const __m128i_u *)__a, __b); }
__avx2_fn void _mm_maskstore_epi64(long long *__a, __m128i __b, __m128i __c) { __asm__("vpmaskmovq %2, %1, %0" : "+m"(*(__m128i_u *)__a) : "x"(__b), "x"(__c)); }
/* The mask is used up; a lane whose mask has no top bit keeps the value of src. */
#define __x86_gather(type, insn, src, p, index, mask, scale)                                          \
  __extension__({                                                                                     \
    type __r = (src), __m = (mask);                                                                   \
    __asm__(insn " %1, (%3,%2,%c4), %0" : "+&x"(__r), "+&x"(__m)                                      \
            : "x"(index), "r"((const void *)(p)), "i"(scale) : "memory");                             \
    __r;                                                                                              \
  })
#define _mm_mask_i32gather_ps(src, p, index, mask, scale) \
  __x86_gather(__m128, "vgatherdps", (__m128)(src), p, (__m128i)(index), (__m128)(mask), scale)
#define _mm_i32gather_ps(p, index, scale) \
  __x86_gather(__m128, "vgatherdps", (__m128){0}, p, (__m128i)(index), (__m128)_mm_set1_epi64x(-1), scale)
#define _mm256_mask_i32gather_ps(src, p, index, mask, scale) \
  __x86_gather(__m256, "vgatherdps", (__m256)(src), p, (__m256i)(index), (__m256)(mask), scale)
#define _mm256_i32gather_ps(p, index, scale) \
  __x86_gather(__m256, "vgatherdps", (__m256){0}, p, (__m256i)(index), (__m256)_mm256_set1_epi64x(-1), scale)
#define _mm_mask_i32gather_pd(src, p, index, mask, scale) \
  __x86_gather(__m128d, "vgatherdpd", (__m128d)(src), p, (__m128i)(index), (__m128d)(mask), scale)
#define _mm_i32gather_pd(p, index, scale) \
  __x86_gather(__m128d, "vgatherdpd", (__m128d){0}, p, (__m128i)(index), (__m128d)_mm_set1_epi64x(-1), scale)
#define _mm256_mask_i32gather_pd(src, p, index, mask, scale) \
  __x86_gather(__m256d, "vgatherdpd", (__m256d)(src), p, (__m128i)(index), (__m256d)(mask), scale)
#define _mm256_i32gather_pd(p, index, scale) \
  __x86_gather(__m256d, "vgatherdpd", (__m256d){0}, p, (__m128i)(index), (__m256d)_mm256_set1_epi64x(-1), scale)
#define _mm_mask_i32gather_epi32(src, p, index, mask, scale) \
  __x86_gather(__m128i, "vpgatherdd", (__m128i)(src), p, (__m128i)(index), (__m128i)(mask), scale)
#define _mm_i32gather_epi32(p, index, scale) \
  __x86_gather(__m128i, "vpgatherdd", (__m128i){0}, p, (__m128i)(index), (__m128i)_mm_set1_epi64x(-1), scale)
#define _mm256_mask_i32gather_epi32(src, p, index, mask, scale) \
  __x86_gather(__m256i, "vpgatherdd", (__m256i)(src), p, (__m256i)(index), (__m256i)(mask), scale)
#define _mm256_i32gather_epi32(p, index, scale) \
  __x86_gather(__m256i, "vpgatherdd", (__m256i){0}, p, (__m256i)(index), (__m256i)_mm256_set1_epi64x(-1), scale)
#define _mm_mask_i32gather_epi64(src, p, index, mask, scale) \
  __x86_gather(__m128i, "vpgatherdq", (__m128i)(src), p, (__m128i)(index), (__m128i)(mask), scale)
#define _mm_i32gather_epi64(p, index, scale) \
  __x86_gather(__m128i, "vpgatherdq", (__m128i){0}, p, (__m128i)(index), (__m128i)_mm_set1_epi64x(-1), scale)
#define _mm256_mask_i32gather_epi64(src, p, index, mask, scale) \
  __x86_gather(__m256i, "vpgatherdq", (__m256i)(src), p, (__m128i)(index), (__m256i)(mask), scale)
#define _mm256_i32gather_epi64(p, index, scale) \
  __x86_gather(__m256i, "vpgatherdq", (__m256i){0}, p, (__m128i)(index), (__m256i)_mm256_set1_epi64x(-1), scale)
#define _mm_mask_i64gather_ps(src, p, index, mask, scale) \
  __x86_gather(__m128, "vgatherqps", (__m128)(src), p, (__m128i)(index), (__m128)(mask), scale)
#define _mm_i64gather_ps(p, index, scale) \
  __x86_gather(__m128, "vgatherqps", (__m128){0}, p, (__m128i)(index), (__m128)_mm_set1_epi64x(-1), scale)
#define _mm256_mask_i64gather_ps(src, p, index, mask, scale) \
  __x86_gather(__m128, "vgatherqps", (__m128)(src), p, (__m256i)(index), (__m128)(mask), scale)
#define _mm256_i64gather_ps(p, index, scale) \
  __x86_gather(__m128, "vgatherqps", (__m128){0}, p, (__m256i)(index), (__m128)_mm_set1_epi64x(-1), scale)
#define _mm_mask_i64gather_pd(src, p, index, mask, scale) \
  __x86_gather(__m128d, "vgatherqpd", (__m128d)(src), p, (__m128i)(index), (__m128d)(mask), scale)
#define _mm_i64gather_pd(p, index, scale) \
  __x86_gather(__m128d, "vgatherqpd", (__m128d){0}, p, (__m128i)(index), (__m128d)_mm_set1_epi64x(-1), scale)
#define _mm256_mask_i64gather_pd(src, p, index, mask, scale) \
  __x86_gather(__m256d, "vgatherqpd", (__m256d)(src), p, (__m256i)(index), (__m256d)(mask), scale)
#define _mm256_i64gather_pd(p, index, scale) \
  __x86_gather(__m256d, "vgatherqpd", (__m256d){0}, p, (__m256i)(index), (__m256d)_mm256_set1_epi64x(-1), scale)
#define _mm_mask_i64gather_epi32(src, p, index, mask, scale) \
  __x86_gather(__m128i, "vpgatherqd", (__m128i)(src), p, (__m128i)(index), (__m128i)(mask), scale)
#define _mm_i64gather_epi32(p, index, scale) \
  __x86_gather(__m128i, "vpgatherqd", (__m128i){0}, p, (__m128i)(index), (__m128i)_mm_set1_epi64x(-1), scale)
#define _mm256_mask_i64gather_epi32(src, p, index, mask, scale) \
  __x86_gather(__m128i, "vpgatherqd", (__m128i)(src), p, (__m256i)(index), (__m128i)(mask), scale)
#define _mm256_i64gather_epi32(p, index, scale) \
  __x86_gather(__m128i, "vpgatherqd", (__m128i){0}, p, (__m256i)(index), (__m128i)_mm_set1_epi64x(-1), scale)
#define _mm_mask_i64gather_epi64(src, p, index, mask, scale) \
  __x86_gather(__m128i, "vpgatherqq", (__m128i)(src), p, (__m128i)(index), (__m128i)(mask), scale)
#define _mm_i64gather_epi64(p, index, scale) \
  __x86_gather(__m128i, "vpgatherqq", (__m128i){0}, p, (__m128i)(index), (__m128i)_mm_set1_epi64x(-1), scale)
#define _mm256_mask_i64gather_epi64(src, p, index, mask, scale) \
  __x86_gather(__m256i, "vpgatherqq", (__m256i)(src), p, (__m256i)(index), (__m256i)(mask), scale)
#define _mm256_i64gather_epi64(p, index, scale) \
  __x86_gather(__m256i, "vpgatherqq", (__m256i){0}, p, (__m256i)(index), (__m256i)_mm256_set1_epi64x(-1), scale)

/* All lanes in one. The products and sums wrap. */
#define __x86_fold16(v, op) \
  v = v op __builtin_shufflevector(v, v, 4, 5, 6, 7, -1, -1, -1, -1); \
  v = v op __builtin_shufflevector(v, v, 2, 3, -1, -1, -1, -1, -1, -1); \
  return (v op __builtin_shufflevector(v, v, 1, -1, -1, -1, -1, -1, -1, -1))[0]
#define __x86_fold8(v, op) \
  v = v op __builtin_shufflevector(v, v, 8, 9, 10, 11, 12, 13, 14, 15, -1, -1, -1, -1, -1, -1, -1, -1); \
  v = v op __builtin_shufflevector(v, v, 4, 5, 6, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1); \
  v = v op __builtin_shufflevector(v, v, 2, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1); \
  return (v op __builtin_shufflevector(v, v, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1))[0]
__avx2_fn short _mm_reduce_add_epi16(__m128i __a) { __v8hu __v = (__v8hu)__a; __x86_fold16(__v, +); }
__avx2_fn short _mm256_reduce_add_epi16(__m256i __a) { __v8hu __v = (__v8hu)_mm256_castsi256_si128(__a) + (__v8hu)_mm256_extracti128_si256(__a, 1); __x86_fold16(__v, +); }
__avx2_fn short _mm_reduce_mul_epi16(__m128i __a) { __v8hu __v = (__v8hu)__a; __x86_fold16(__v, *); }
__avx2_fn short _mm256_reduce_mul_epi16(__m256i __a) { __v8hu __v = (__v8hu)_mm256_castsi256_si128(__a) * (__v8hu)_mm256_extracti128_si256(__a, 1); __x86_fold16(__v, *); }
__avx2_fn short _mm_reduce_and_epi16(__m128i __a) { __v8hu __v = (__v8hu)__a; __x86_fold16(__v, &); }
__avx2_fn short _mm256_reduce_and_epi16(__m256i __a) { __v8hu __v = (__v8hu)_mm256_castsi256_si128(__a) & (__v8hu)_mm256_extracti128_si256(__a, 1); __x86_fold16(__v, &); }
__avx2_fn short _mm_reduce_or_epi16(__m128i __a) { __v8hu __v = (__v8hu)__a; __x86_fold16(__v, |); }
__avx2_fn short _mm256_reduce_or_epi16(__m256i __a) { __v8hu __v = (__v8hu)_mm256_castsi256_si128(__a) | (__v8hu)_mm256_extracti128_si256(__a, 1); __x86_fold16(__v, |); }
__avx2_fn short _mm_reduce_max_epi16(__m128i __a) { __a = _mm_max_epi16(__a, _mm_srli_si128(__a, 8)); __a = _mm_max_epi16(__a, _mm_srli_si128(__a, 4)); __a = _mm_max_epi16(__a, _mm_srli_si128(__a, 2)); return (short)_mm_cvtsi128_si32(__a); }
__avx2_fn short _mm256_reduce_max_epi16(__m256i __a) { return _mm_reduce_max_epi16(_mm_max_epi16(_mm256_castsi256_si128(__a), _mm256_extracti128_si256(__a, 1))); }
__avx2_fn short _mm_reduce_min_epi16(__m128i __a) { __a = _mm_min_epi16(__a, _mm_srli_si128(__a, 8)); __a = _mm_min_epi16(__a, _mm_srli_si128(__a, 4)); __a = _mm_min_epi16(__a, _mm_srli_si128(__a, 2)); return (short)_mm_cvtsi128_si32(__a); }
__avx2_fn short _mm256_reduce_min_epi16(__m256i __a) { return _mm_reduce_min_epi16(_mm_min_epi16(_mm256_castsi256_si128(__a), _mm256_extracti128_si256(__a, 1))); }
__avx2_fn unsigned short _mm_reduce_max_epu16(__m128i __a) { __a = _mm_max_epu16(__a, _mm_srli_si128(__a, 8)); __a = _mm_max_epu16(__a, _mm_srli_si128(__a, 4)); __a = _mm_max_epu16(__a, _mm_srli_si128(__a, 2)); return (unsigned short)_mm_cvtsi128_si32(__a); }
__avx2_fn unsigned short _mm256_reduce_max_epu16(__m256i __a) { return _mm_reduce_max_epu16(_mm_max_epu16(_mm256_castsi256_si128(__a), _mm256_extracti128_si256(__a, 1))); }
__avx2_fn unsigned short _mm_reduce_min_epu16(__m128i __a) { __a = _mm_min_epu16(__a, _mm_srli_si128(__a, 8)); __a = _mm_min_epu16(__a, _mm_srli_si128(__a, 4)); __a = _mm_min_epu16(__a, _mm_srli_si128(__a, 2)); return (unsigned short)_mm_cvtsi128_si32(__a); }
__avx2_fn unsigned short _mm256_reduce_min_epu16(__m256i __a) { return _mm_reduce_min_epu16(_mm_min_epu16(_mm256_castsi256_si128(__a), _mm256_extracti128_si256(__a, 1))); }
__avx2_fn char _mm_reduce_add_epi8(__m128i __a) { __v16qu __v = (__v16qu)__a; __x86_fold8(__v, +); }
__avx2_fn char _mm256_reduce_add_epi8(__m256i __a) { __v16qu __v = (__v16qu)_mm256_castsi256_si128(__a) + (__v16qu)_mm256_extracti128_si256(__a, 1); __x86_fold8(__v, +); }
__avx2_fn char _mm_reduce_mul_epi8(__m128i __a) { __v16qu __v = (__v16qu)__a; __x86_fold8(__v, *); }
__avx2_fn char _mm256_reduce_mul_epi8(__m256i __a) { __v16qu __v = (__v16qu)_mm256_castsi256_si128(__a) * (__v16qu)_mm256_extracti128_si256(__a, 1); __x86_fold8(__v, *); }
__avx2_fn char _mm_reduce_and_epi8(__m128i __a) { __v16qu __v = (__v16qu)__a; __x86_fold8(__v, &); }
__avx2_fn char _mm256_reduce_and_epi8(__m256i __a) { __v16qu __v = (__v16qu)_mm256_castsi256_si128(__a) & (__v16qu)_mm256_extracti128_si256(__a, 1); __x86_fold8(__v, &); }
__avx2_fn char _mm_reduce_or_epi8(__m128i __a) { __v16qu __v = (__v16qu)__a; __x86_fold8(__v, |); }
__avx2_fn char _mm256_reduce_or_epi8(__m256i __a) { __v16qu __v = (__v16qu)_mm256_castsi256_si128(__a) | (__v16qu)_mm256_extracti128_si256(__a, 1); __x86_fold8(__v, |); }
__avx2_fn signed char _mm_reduce_max_epi8(__m128i __a) { __a = _mm_max_epi8(__a, _mm_srli_si128(__a, 8)); __a = _mm_max_epi8(__a, _mm_srli_si128(__a, 4)); __a = _mm_max_epi8(__a, _mm_srli_si128(__a, 2)); __a = _mm_max_epi8(__a, _mm_srli_si128(__a, 1)); return (signed char)_mm_cvtsi128_si32(__a); }
__avx2_fn signed char _mm256_reduce_max_epi8(__m256i __a) { return _mm_reduce_max_epi8(_mm_max_epi8(_mm256_castsi256_si128(__a), _mm256_extracti128_si256(__a, 1))); }
__avx2_fn signed char _mm_reduce_min_epi8(__m128i __a) { __a = _mm_min_epi8(__a, _mm_srli_si128(__a, 8)); __a = _mm_min_epi8(__a, _mm_srli_si128(__a, 4)); __a = _mm_min_epi8(__a, _mm_srli_si128(__a, 2)); __a = _mm_min_epi8(__a, _mm_srli_si128(__a, 1)); return (signed char)_mm_cvtsi128_si32(__a); }
__avx2_fn signed char _mm256_reduce_min_epi8(__m256i __a) { return _mm_reduce_min_epi8(_mm_min_epi8(_mm256_castsi256_si128(__a), _mm256_extracti128_si256(__a, 1))); }
__avx2_fn unsigned char _mm_reduce_max_epu8(__m128i __a) { __a = _mm_max_epu8(__a, _mm_srli_si128(__a, 8)); __a = _mm_max_epu8(__a, _mm_srli_si128(__a, 4)); __a = _mm_max_epu8(__a, _mm_srli_si128(__a, 2)); __a = _mm_max_epu8(__a, _mm_srli_si128(__a, 1)); return (unsigned char)_mm_cvtsi128_si32(__a); }
__avx2_fn unsigned char _mm256_reduce_max_epu8(__m256i __a) { return _mm_reduce_max_epu8(_mm_max_epu8(_mm256_castsi256_si128(__a), _mm256_extracti128_si256(__a, 1))); }
__avx2_fn unsigned char _mm_reduce_min_epu8(__m128i __a) { __a = _mm_min_epu8(__a, _mm_srli_si128(__a, 8)); __a = _mm_min_epu8(__a, _mm_srli_si128(__a, 4)); __a = _mm_min_epu8(__a, _mm_srli_si128(__a, 2)); __a = _mm_min_epu8(__a, _mm_srli_si128(__a, 1)); return (unsigned char)_mm_cvtsi128_si32(__a); }
__avx2_fn unsigned char _mm256_reduce_min_epu8(__m256i __a) { return _mm_reduce_min_epu8(_mm_min_epu8(_mm256_castsi256_si128(__a), _mm256_extracti128_si256(__a, 1))); }

#endif
