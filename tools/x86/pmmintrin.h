/* pmmintrin.h - SSE3. */
#ifndef _PMMINTRIN_H_INCLUDED
#define _PMMINTRIN_H_INCLUDED
#include <emmintrin.h>

#define _MM_DENORMALS_ZERO_MASK 0x0040
#define _MM_DENORMALS_ZERO_ON 0x0040
#define _MM_DENORMALS_ZERO_OFF 0x0000
#define _MM_SET_DENORMALS_ZERO_MODE(mode) _mm_setcsr((_mm_getcsr() & ~_MM_DENORMALS_ZERO_MASK) | (mode))
#define _MM_GET_DENORMALS_ZERO_MODE() (_mm_getcsr() & _MM_DENORMALS_ZERO_MASK)

__x86_fn __m128 _mm_addsub_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}addsubps %2, %0", __a, __b); }
__x86_fn __m128 _mm_hadd_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}haddps %2, %0", __a, __b); }
__x86_fn __m128 _mm_hsub_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}hsubps %2, %0", __a, __b); }
__x86_fn __m128 _mm_movehdup_ps(__m128 __a) { return __builtin_andoc_insn(__m128, "{m}movshdup %1, %0", __a); }
__x86_fn __m128 _mm_moveldup_ps(__m128 __a) { return __builtin_andoc_insn(__m128, "{m}movsldup %1, %0", __a); }
__x86_fn __m128d _mm_addsub_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}addsubpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_hadd_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}haddpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_hsub_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}hsubpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_movedup_pd(__m128d __a) { return __builtin_andoc_insn(__m128d, "{m8}movddup %1, %0", __a); }
#define _mm_loaddup_pd _mm_load1_pd
/* lddqu differs from movdqu only on the Pentium 4. */
__x86_fn __m128i _mm_lddqu_si128(const __m128i_u *__p) { return *__p; }

#endif
