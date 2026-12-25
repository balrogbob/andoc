/* xmmintrin.h - SSE: vectors of four floats. */
#ifndef _XMMINTRIN_H_INCLUDED
#define _XMMINTRIN_H_INCLUDED
#include <mmintrin.h>
#include <mm_malloc.h>

typedef float __m128 __attribute__((__vector_size__(16), __may_alias__));
typedef float __m128_u __attribute__((__vector_size__(16), __may_alias__, __aligned__(1)));
typedef float __v4sf __attribute__((__vector_size__(16)));
typedef int __v4si __attribute__((__vector_size__(16)));
typedef unsigned __v4su __attribute__((__vector_size__(16)));
typedef long long __v2di __attribute__((__vector_size__(16)));

#define _MM_SHUFFLE(z, y, x, w) (((z) << 6) | ((y) << 4) | ((x) << 2) | (w))

enum _mm_hint {
  _MM_HINT_NTA = 0, _MM_HINT_T2 = 1, _MM_HINT_T1 = 2, _MM_HINT_T0 = 3,
  _MM_HINT_ET1 = 6, _MM_HINT_ET0 = 7, _MM_HINT_IT1 = 18, _MM_HINT_IT0 = 19
};
#define _mm_prefetch(p, hint) __builtin_prefetch((const void *)(p), ((hint) >> 2) & 1, (hint) & 3)

/* The control register. */
#define _MM_EXCEPT_MASK 0x003f
#define _MM_EXCEPT_INVALID 0x0001
#define _MM_EXCEPT_DENORM 0x0002
#define _MM_EXCEPT_DIV_ZERO 0x0004
#define _MM_EXCEPT_OVERFLOW 0x0008
#define _MM_EXCEPT_UNDERFLOW 0x0010
#define _MM_EXCEPT_INEXACT 0x0020
#define _MM_MASK_MASK 0x1f80
#define _MM_MASK_INVALID 0x0080
#define _MM_MASK_DENORM 0x0100
#define _MM_MASK_DIV_ZERO 0x0200
#define _MM_MASK_OVERFLOW 0x0400
#define _MM_MASK_UNDERFLOW 0x0800
#define _MM_MASK_INEXACT 0x1000
#define _MM_ROUND_MASK 0x6000
#define _MM_ROUND_NEAREST 0x0000
#define _MM_ROUND_DOWN 0x2000
#define _MM_ROUND_UP 0x4000
#define _MM_ROUND_TOWARD_ZERO 0x6000
#define _MM_FLUSH_ZERO_MASK 0x8000
#define _MM_FLUSH_ZERO_ON 0x8000
#define _MM_FLUSH_ZERO_OFF 0x0000

__x86_fn unsigned _mm_getcsr(void) {
  unsigned __r;
  __asm__ __volatile__("stmxcsr %0" : "=m"(__r));
  return __r;
}
__x86_fn void _mm_setcsr(unsigned __a) { __asm__ __volatile__("ldmxcsr %0" : : "m"(__a)); }
__x86_fn unsigned _MM_GET_EXCEPTION_STATE(void) { return _mm_getcsr() & _MM_EXCEPT_MASK; }
__x86_fn unsigned _MM_GET_EXCEPTION_MASK(void) { return _mm_getcsr() & _MM_MASK_MASK; }
__x86_fn unsigned _MM_GET_ROUNDING_MODE(void) { return _mm_getcsr() & _MM_ROUND_MASK; }
__x86_fn unsigned _MM_GET_FLUSH_ZERO_MODE(void) { return _mm_getcsr() & _MM_FLUSH_ZERO_MASK; }
__x86_fn void _MM_SET_EXCEPTION_STATE(unsigned __a) { _mm_setcsr((_mm_getcsr() & ~_MM_EXCEPT_MASK) | __a); }
__x86_fn void _MM_SET_EXCEPTION_MASK(unsigned __a) { _mm_setcsr((_mm_getcsr() & ~_MM_MASK_MASK) | __a); }
__x86_fn void _MM_SET_ROUNDING_MODE(unsigned __a) { _mm_setcsr((_mm_getcsr() & ~_MM_ROUND_MASK) | __a); }
__x86_fn void _MM_SET_FLUSH_ZERO_MODE(unsigned __a) { _mm_setcsr((_mm_getcsr() & ~_MM_FLUSH_ZERO_MASK) | __a); }

/* Making, loading and storing vectors. */
__x86_fn __m128 _mm_setzero_ps(void) { return (__m128){0, 0, 0, 0}; }
__x86_fn __m128 _mm_undefined_ps(void) { return (__m128){0, 0, 0, 0}; }
__x86_fn __m128 _mm_set_ss(float __a) { return (__m128){__a, 0, 0, 0}; }
__x86_fn __m128 _mm_set1_ps(float __a) { return (__m128){__a, __a, __a, __a}; }
__x86_fn __m128 _mm_set_ps(float __d, float __c, float __b, float __a) { return (__m128){__a, __b, __c, __d}; }
__x86_fn __m128 _mm_setr_ps(float __a, float __b, float __c, float __d) { return (__m128){__a, __b, __c, __d}; }
__x86_fn __m128 _mm_load_ss(const float *__p) { return (__m128){*__p, 0, 0, 0}; }
__x86_fn __m128 _mm_load1_ps(const float *__p) { float __a = *__p; return (__m128){__a, __a, __a, __a}; }
__x86_fn __m128 _mm_load_ps(const float *__p) { return *(const __m128 *)__p; }
__x86_fn __m128 _mm_loadu_ps(const float *__p) { return *(const __m128_u *)__p; }
__x86_fn __m128 _mm_loadr_ps(const float *__p) { return __builtin_andoc_insn(__m128, "shufps $27, %0, %0", *(const __m128 *)__p); }
__x86_fn void _mm_store_ss(float *__p, __m128 __a) { *__p = __a[0]; }
__x86_fn void _mm_store_ps(float *__p, __m128 __a) { *(__m128 *)__p = __a; }
__x86_fn void _mm_storeu_ps(float *__p, __m128 __a) { *(__m128_u *)__p = __a; }
__x86_fn void _mm_store1_ps(float *__p, __m128 __a) { *(__m128 *)__p = __builtin_andoc_insn(__m128, "shufps $0, %0, %0", __a); }
__x86_fn void _mm_storer_ps(float *__p, __m128 __a) { *(__m128 *)__p = __builtin_andoc_insn(__m128, "shufps $27, %0, %0", __a); }
#define _mm_set_ps1 _mm_set1_ps
#define _mm_load_ps1 _mm_load1_ps
#define _mm_store_ps1 _mm_store1_ps
__x86_fn float _mm_cvtss_f32(__m128 __a) { return __a[0]; }
__x86_fn __m128 _mm_loadh_pi(__m128 __a, const __m64 *__p) { return __builtin_andoc_load_insn(__m128, "movhps %1, %0", *__p, __a); }
__x86_fn __m128 _mm_loadl_pi(__m128 __a, const __m64 *__p) { return __builtin_andoc_load_insn(__m128, "movlps %1, %0", *__p, __a); }
__x86_fn void _mm_storeh_pi(__m64 *__p, __m128 __a) { __builtin_andoc_store_insn("movhps %1, %0", *__p, __a); }
__x86_fn void _mm_storel_pi(__m64 *__p, __m128 __a) { *(__x86_di *)__p = ((__v2di)__a)[0]; }
__x86_fn void _mm_stream_ps(float *__p, __m128 __a) { __builtin_andoc_store_insn("movntps %1, %0", *(__m128 *)__p, __a); }
__x86_fn void _mm_stream_pi(__m64 *__p, __m64 __a) { __builtin_andoc_store_insn("movnti %1, %0", *__p, (long long)__a); }

/* Arithmetic. */
__x86_fn __m128 _mm_add_ps(__m128 __a, __m128 __b) { return __a + __b; }
__x86_fn __m128 _mm_sub_ps(__m128 __a, __m128 __b) { return __a - __b; }
__x86_fn __m128 _mm_mul_ps(__m128 __a, __m128 __b) { return __a * __b; }
__x86_fn __m128 _mm_div_ps(__m128 __a, __m128 __b) { return __a / __b; }
__x86_fn __m128 _mm_sqrt_ps(__m128 __a) { return __builtin_andoc_insn(__m128, "{m}sqrtps %1, %0", __a); }
__x86_fn __m128 _mm_rcp_ps(__m128 __a) { return __builtin_andoc_insn(__m128, "{m}rcpps %1, %0", __a); }
__x86_fn __m128 _mm_rsqrt_ps(__m128 __a) { return __builtin_andoc_insn(__m128, "{m}rsqrtps %1, %0", __a); }
__x86_fn __m128 _mm_min_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}minps %2, %0", __a, __b); }
__x86_fn __m128 _mm_max_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}maxps %2, %0", __a, __b); }
__x86_fn __m128 _mm_add_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}addss %2, %0", __a, __b); }
__x86_fn __m128 _mm_sub_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}subss %2, %0", __a, __b); }
__x86_fn __m128 _mm_mul_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}mulss %2, %0", __a, __b); }
__x86_fn __m128 _mm_div_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}divss %2, %0", __a, __b); }
__x86_fn __m128 _mm_min_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}minss %2, %0", __a, __b); }
__x86_fn __m128 _mm_max_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}maxss %2, %0", __a, __b); }
__x86_fn __m128 _mm_sqrt_ss(__m128 __a) { return __builtin_andoc_insn(__m128, "sqrtss %0, %0", __a); }
__x86_fn __m128 _mm_rcp_ss(__m128 __a) { return __builtin_andoc_insn(__m128, "rcpss %0, %0", __a); }
__x86_fn __m128 _mm_rsqrt_ss(__m128 __a) { return __builtin_andoc_insn(__m128, "rsqrtss %0, %0", __a); }
__x86_fn __m128 _mm_and_ps(__m128 __a, __m128 __b) { return (__m128)((__v4su)__a & (__v4su)__b); }
__x86_fn __m128 _mm_andnot_ps(__m128 __a, __m128 __b) { return (__m128)(~(__v4su)__a & (__v4su)__b); }
__x86_fn __m128 _mm_or_ps(__m128 __a, __m128 __b) { return (__m128)((__v4su)__a | (__v4su)__b); }
__x86_fn __m128 _mm_xor_ps(__m128 __a, __m128 __b) { return (__m128)((__v4su)__a ^ (__v4su)__b); }

/* Shuffling. */
#define _mm_shuffle_ps(a, b, n) __builtin_andoc_insn(__m128, "{m}shufps %3, %2, %0", (__m128)(a), (__m128)(b), (n))
__x86_fn __m128 _mm_move_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "movss %2, %0", __a, __b); }
__x86_fn __m128 _mm_movehl_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "movhlps %2, %0", __a, __b); }
__x86_fn __m128 _mm_movelh_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "movlhps %2, %0", __a, __b); }
__x86_fn __m128 _mm_unpackhi_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}unpckhps %2, %0", __a, __b); }
__x86_fn __m128 _mm_unpacklo_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}unpcklps %2, %0", __a, __b); }
__x86_fn int _mm_movemask_ps(__m128 __a) { return __builtin_andoc_insn(int, "movmskps %1, %0", __a); }
#define _MM_TRANSPOSE4_PS(row0, row1, row2, row3)                       \
  do {                                                                  \
    __m128 __t0 = (row0), __t1 = (row1), __t2 = (row2), __t3 = (row3); \
    __m128 __t4 = _mm_unpacklo_ps(__t0, __t1);                          \
    __m128 __t5 = _mm_unpacklo_ps(__t2, __t3);                          \
    __m128 __t6 = _mm_unpackhi_ps(__t0, __t1);                          \
    __m128 __t7 = _mm_unpackhi_ps(__t2, __t3);                          \
    (row0) = _mm_movelh_ps(__t4, __t5);                                 \
    (row1) = _mm_movehl_ps(__t5, __t4);                                 \
    (row2) = _mm_movelh_ps(__t6, __t7);                                 \
    (row3) = _mm_movehl_ps(__t7, __t6);                                 \
  } while (0)

/* Comparisons. The _ss forms with > swap the operands and put the result in a. */
__x86_fn __m128 _mm_cmpeq_ps(__m128 __a, __m128 __b) { return (__m128)(__a == __b); }
__x86_fn __m128 _mm_cmplt_ps(__m128 __a, __m128 __b) { return (__m128)(__a < __b); }
__x86_fn __m128 _mm_cmple_ps(__m128 __a, __m128 __b) { return (__m128)(__a <= __b); }
__x86_fn __m128 _mm_cmpgt_ps(__m128 __a, __m128 __b) { return (__m128)(__a > __b); }
__x86_fn __m128 _mm_cmpge_ps(__m128 __a, __m128 __b) { return (__m128)(__a >= __b); }
__x86_fn __m128 _mm_cmpneq_ps(__m128 __a, __m128 __b) { return (__m128)(__a != __b); }
__x86_fn __m128 _mm_cmpnlt_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}cmpnltps %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpnle_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}cmpnleps %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpngt_ps(__m128 __a, __m128 __b) { return _mm_cmpnlt_ps(__b, __a); }
__x86_fn __m128 _mm_cmpnge_ps(__m128 __a, __m128 __b) { return _mm_cmpnle_ps(__b, __a); }
__x86_fn __m128 _mm_cmpord_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}cmpordps %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpunord_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m}cmpunordps %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpeq_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}cmpeqss %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmplt_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}cmpltss %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmple_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}cmpless %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpgt_ss(__m128 __a, __m128 __b) { return _mm_move_ss(__a, _mm_cmplt_ss(__b, __a)); }
__x86_fn __m128 _mm_cmpge_ss(__m128 __a, __m128 __b) { return _mm_move_ss(__a, _mm_cmple_ss(__b, __a)); }
__x86_fn __m128 _mm_cmpneq_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}cmpneqss %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpnlt_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}cmpnltss %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpnle_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}cmpnless %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpngt_ss(__m128 __a, __m128 __b) { return _mm_move_ss(__a, _mm_cmpnlt_ss(__b, __a)); }
__x86_fn __m128 _mm_cmpnge_ss(__m128 __a, __m128 __b) { return _mm_move_ss(__a, _mm_cmpnle_ss(__b, __a)); }
__x86_fn __m128 _mm_cmpord_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}cmpordss %2, %0", __a, __b); }
__x86_fn __m128 _mm_cmpunord_ss(__m128 __a, __m128 __b) { return __builtin_andoc_insn(__m128, "{m4}cmpunordss %2, %0", __a, __b); }
__x86_fn int _mm_comieq_ss(__m128 __a, __m128 __b) { return __a[0] == __b[0]; }
__x86_fn int _mm_comilt_ss(__m128 __a, __m128 __b) { return __a[0] < __b[0]; }
__x86_fn int _mm_comile_ss(__m128 __a, __m128 __b) { return __a[0] <= __b[0]; }
__x86_fn int _mm_comigt_ss(__m128 __a, __m128 __b) { return __a[0] > __b[0]; }
__x86_fn int _mm_comige_ss(__m128 __a, __m128 __b) { return __a[0] >= __b[0]; }
__x86_fn int _mm_comineq_ss(__m128 __a, __m128 __b) { return __a[0] != __b[0]; }
#define _mm_ucomieq_ss _mm_comieq_ss
#define _mm_ucomilt_ss _mm_comilt_ss
#define _mm_ucomile_ss _mm_comile_ss
#define _mm_ucomigt_ss _mm_comigt_ss
#define _mm_ucomige_ss _mm_comige_ss
#define _mm_ucomineq_ss _mm_comineq_ss

/* Conversions. A number that does not fit gives 0x80000000, which C does not promise. */
__x86_fn int _mm_cvtss_si32(__m128 __a) { return __builtin_andoc_insn(int, "{m4}cvtss2si %1, %0", __a); }
__x86_fn int _mm_cvttss_si32(__m128 __a) { return __builtin_andoc_insn(int, "{m4}cvttss2si %1, %0", __a); }
__x86_fn long long _mm_cvtss_si64(__m128 __a) { return __builtin_andoc_insn(long long, "{m4}cvtss2si %1, %0", __a); }
__x86_fn long long _mm_cvttss_si64(__m128 __a) { return __builtin_andoc_insn(long long, "{m4}cvttss2si %1, %0", __a); }
__x86_fn __m128 _mm_cvtsi32_ss(__m128 __a, int __b) { return __builtin_andoc_insn(__m128, "cvtsi2ssl %2, %0", __a, __b); }
__x86_fn __m128 _mm_cvtsi64_ss(__m128 __a, long long __b) { return __builtin_andoc_insn(__m128, "cvtsi2ssq %2, %0", __a, __b); }
#define _mm_cvt_ss2si _mm_cvtss_si32
#define _mm_cvtt_ss2si _mm_cvttss_si32
#define _mm_cvtss_si64x _mm_cvtss_si64
#define _mm_cvttss_si64x _mm_cvttss_si64
#define _mm_cvt_si2ss _mm_cvtsi32_ss
#define _mm_cvtsi64x_ss _mm_cvtsi64_ss

/* With vectors of 64 bits. */
__x86_fn __m64 _mm_cvtps_pi32(__m128 __a) { return __builtin_andoc_insn(__m64, "cvtps2dq %1, %0", __a); }
__x86_fn __m64 _mm_cvttps_pi32(__m128 __a) { return __builtin_andoc_insn(__m64, "cvttps2dq %1, %0", __a); }
__x86_fn __m128 _mm_cvtpi32_ps(__m128 __a, __m64 __b) {
  return __builtin_andoc_insn(__m128, "{m}shufps $228, %2, %0", __builtin_andoc_insn(__m128, "cvtdq2ps %1, %0", __b), __a);
}
__x86_fn __m128 _mm_cvtpi16_ps(__m64 __a) { return __builtin_andoc_insn(__m128, "movq %1, %0; punpcklwd %0, %0; psrad $16, %0; cvtdq2ps %0, %0", __a); }
__x86_fn __m128 _mm_cvtpu16_ps(__m64 __a) { return __builtin_andoc_insn(__m128, "movq %1, %0; punpcklwd %2, %0; cvtdq2ps %0, %0", __a, _mm_setzero_si64()); }
__x86_fn __m128 _mm_cvtpi8_ps(__m64 __a) { return __builtin_andoc_insn(__m128, "movq %1, %0; punpcklbw %0, %0; punpcklwd %0, %0; psrad $24, %0; cvtdq2ps %0, %0", __a); }
__x86_fn __m128 _mm_cvtpu8_ps(__m64 __a) { return __builtin_andoc_insn(__m128, "movq %1, %0; punpcklbw %2, %0; punpcklwd %2, %0; cvtdq2ps %0, %0", __a, _mm_setzero_si64()); }
__x86_fn __m128 _mm_cvtpi32x2_ps(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m128, "movq %1, %0; punpcklqdq %2, %0; cvtdq2ps %0, %0", __a, __b); }
__x86_fn __m64 _mm_cvtps_pi16(__m128 __a) { return __builtin_andoc_insn(__m64, "cvtps2dq %1, %0; packssdw %0, %0", __a); }
__x86_fn __m64 _mm_cvtps_pi8(__m128 __a) { return __builtin_andoc_insn(__m64, "cvtps2dq %1, %0; packssdw %2, %0; packsswb %2, %0", __a, _mm_setzero_ps()); }
#define _mm_cvt_ps2pi _mm_cvtps_pi32
#define _mm_cvtt_ps2pi _mm_cvttps_pi32
#define _mm_cvt_pi2ps _mm_cvtpi32_ps
#define _mm_extract_pi16(a, n) ((int)(unsigned short)((__v4hi)(__m64)(a))[(n) & 3])
#define _mm_insert_pi16(a, b, n) \
  __extension__({ int __t = (b); __builtin_andoc_insn(__m64, "pinsrw %3, %2, %0", (__m64)(a), __t, (n) & 3); })
#define _mm_shuffle_pi16(a, n) __builtin_andoc_insn(__m64, "pshuflw %2, %1, %0", (__m64)(a), (n))
__x86_fn __m64 _mm_max_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pmaxsw %2, %0", __a, __b); }
__x86_fn __m64 _mm_max_pu8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pmaxub %2, %0", __a, __b); }
__x86_fn __m64 _mm_min_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pminsw %2, %0", __a, __b); }
__x86_fn __m64 _mm_min_pu8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pminub %2, %0", __a, __b); }
__x86_fn int _mm_movemask_pi8(__m64 __a) { return __builtin_andoc_insn(int, "pmovmskb %1, %0", __a) & 255; }
__x86_fn __m64 _mm_mulhi_pu16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pmulhuw %2, %0", __a, __b); }
__x86_fn __m64 _mm_avg_pu8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pavgb %2, %0", __a, __b); }
__x86_fn __m64 _mm_avg_pu16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pavgw %2, %0", __a, __b); }
__x86_fn __m64 _mm_sad_pu8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "psadbw %2, %0", __a, __b); }
/* maskmovdqu may fault on the 8 bytes behind, even if their mask is 0. */
__x86_fn void _mm_maskmove_si64(__m64 __a, __m64 __m, char *__p) {
  for (int __i = 0; __i < 8; __i++)
    if (((__v8qs)__m)[__i] < 0)
      __p[__i] = ((__v8qi)__a)[__i];
}
#define _m_pextrw _mm_extract_pi16
#define _m_pinsrw _mm_insert_pi16
#define _m_pshufw _mm_shuffle_pi16
#define _m_pmaxsw _mm_max_pi16
#define _m_pmaxub _mm_max_pu8
#define _m_pminsw _mm_min_pi16
#define _m_pminub _mm_min_pu8
#define _m_pmovmskb _mm_movemask_pi8
#define _m_pmulhuw _mm_mulhi_pu16
#define _m_maskmovq _mm_maskmove_si64
#define _m_pavgb _mm_avg_pu8
#define _m_pavgw _mm_avg_pu16
#define _m_psadbw _mm_sad_pu8

__x86_fn void _mm_sfence(void) { __asm__ __volatile__("sfence" : : : "memory"); }
__x86_fn void _mm_pause(void) { __asm__ __volatile__("pause"); }

/* Comparisons by number. The name says what holds, whether it holds if one operand
   is a NaN (unordered) or not (ordered), and whether a quiet NaN raises (signaling).
   These are the numbers that SSE has; avxintrin.h has the others. */
#define _CMP_EQ_OQ 0x00
#define _CMP_LT_OS 0x01
#define _CMP_LE_OS 0x02
#define _CMP_UNORD_Q 0x03
#define _CMP_NEQ_UQ 0x04
#define _CMP_NLT_US 0x05
#define _CMP_NLE_US 0x06
#define _CMP_ORD_Q 0x07
#define _mm_cmp_ps(a, b, n) __builtin_andoc_insn(__m128, "{mu}vcmpps %3, %2, %1, %0", (__m128)(a), (__m128)(b), (n))
#define _mm_cmp_ss(a, b, n) __builtin_andoc_insn(__m128, "{m4}vcmpss %3, %2, %1, %0", (__m128)(a), (__m128)(b), (n))

#endif
