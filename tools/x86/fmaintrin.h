/* fmaintrin.h - FMA: a * b + c with one rounding. The packed forms add to the
   register of c, which is right for sums in loops; the scalar ones have to keep
   the upper lanes of a. */
#ifndef _FMAINTRIN_H_INCLUDED
#define _FMAINTRIN_H_INCLUDED
#include <avxintrin.h>

__x86_fn __m128 _mm_fmadd_ps(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{mu}vfmadd231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m128d _mm_fmadd_pd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{mu}vfmadd231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m256 _mm256_fmadd_ps(__m256 __a, __m256 __b, __m256 __c) { return __builtin_andoc_insn(__m256, "{mu}vfmadd231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m256d _mm256_fmadd_pd(__m256d __a, __m256d __b, __m256d __c) { return __builtin_andoc_insn(__m256d, "{mu}vfmadd231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m128 _mm_fmadd_ss(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{m4}vfmadd213ss %3, %2, %0", __a, __b, __c); }
__x86_fn __m128d _mm_fmadd_sd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{m8}vfmadd213sd %3, %2, %0", __a, __b, __c); }
__x86_fn __m128 _mm_fmsub_ps(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{mu}vfmsub231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m128d _mm_fmsub_pd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{mu}vfmsub231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m256 _mm256_fmsub_ps(__m256 __a, __m256 __b, __m256 __c) { return __builtin_andoc_insn(__m256, "{mu}vfmsub231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m256d _mm256_fmsub_pd(__m256d __a, __m256d __b, __m256d __c) { return __builtin_andoc_insn(__m256d, "{mu}vfmsub231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m128 _mm_fmsub_ss(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{m4}vfmsub213ss %3, %2, %0", __a, __b, __c); }
__x86_fn __m128d _mm_fmsub_sd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{m8}vfmsub213sd %3, %2, %0", __a, __b, __c); }
__x86_fn __m128 _mm_fnmadd_ps(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{mu}vfnmadd231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m128d _mm_fnmadd_pd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{mu}vfnmadd231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m256 _mm256_fnmadd_ps(__m256 __a, __m256 __b, __m256 __c) { return __builtin_andoc_insn(__m256, "{mu}vfnmadd231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m256d _mm256_fnmadd_pd(__m256d __a, __m256d __b, __m256d __c) { return __builtin_andoc_insn(__m256d, "{mu}vfnmadd231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m128 _mm_fnmadd_ss(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{m4}vfnmadd213ss %3, %2, %0", __a, __b, __c); }
__x86_fn __m128d _mm_fnmadd_sd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{m8}vfnmadd213sd %3, %2, %0", __a, __b, __c); }
__x86_fn __m128 _mm_fnmsub_ps(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{mu}vfnmsub231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m128d _mm_fnmsub_pd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{mu}vfnmsub231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m256 _mm256_fnmsub_ps(__m256 __a, __m256 __b, __m256 __c) { return __builtin_andoc_insn(__m256, "{mu}vfnmsub231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m256d _mm256_fnmsub_pd(__m256d __a, __m256d __b, __m256d __c) { return __builtin_andoc_insn(__m256d, "{mu}vfnmsub231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m128 _mm_fnmsub_ss(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{m4}vfnmsub213ss %3, %2, %0", __a, __b, __c); }
__x86_fn __m128d _mm_fnmsub_sd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{m8}vfnmsub213sd %3, %2, %0", __a, __b, __c); }
__x86_fn __m128 _mm_fmaddsub_ps(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{mu}vfmaddsub231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m128d _mm_fmaddsub_pd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{mu}vfmaddsub231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m256 _mm256_fmaddsub_ps(__m256 __a, __m256 __b, __m256 __c) { return __builtin_andoc_insn(__m256, "{mu}vfmaddsub231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m256d _mm256_fmaddsub_pd(__m256d __a, __m256d __b, __m256d __c) { return __builtin_andoc_insn(__m256d, "{mu}vfmaddsub231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m128 _mm_fmsubadd_ps(__m128 __a, __m128 __b, __m128 __c) { return __builtin_andoc_insn(__m128, "{mu}vfmsubadd231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m128d _mm_fmsubadd_pd(__m128d __a, __m128d __b, __m128d __c) { return __builtin_andoc_insn(__m128d, "{mu}vfmsubadd231pd %3, %2, %0", __c, __a, __b); }
__x86_fn __m256 _mm256_fmsubadd_ps(__m256 __a, __m256 __b, __m256 __c) { return __builtin_andoc_insn(__m256, "{mu}vfmsubadd231ps %3, %2, %0", __c, __a, __b); }
__x86_fn __m256d _mm256_fmsubadd_pd(__m256d __a, __m256d __b, __m256d __c) { return __builtin_andoc_insn(__m256d, "{mu}vfmsubadd231pd %3, %2, %0", __c, __a, __b); }

#endif
