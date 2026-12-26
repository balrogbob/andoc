/* emmintrin.h - SSE2: vectors of two doubles and of integers. */
#ifndef _EMMINTRIN_H_INCLUDED
#define _EMMINTRIN_H_INCLUDED
#include <xmmintrin.h>

typedef double __m128d __attribute__((__vector_size__(16), __may_alias__));
typedef double __m128d_u __attribute__((__vector_size__(16), __may_alias__, __aligned__(1)));
typedef long long __m128i __attribute__((__vector_size__(16), __may_alias__));
typedef long long __m128i_u __attribute__((__vector_size__(16), __may_alias__, __aligned__(1)));
typedef double __v2df __attribute__((__vector_size__(16)));
typedef unsigned long long __v2du __attribute__((__vector_size__(16)));
typedef short __v8hi __attribute__((__vector_size__(16)));
typedef unsigned short __v8hu __attribute__((__vector_size__(16)));
typedef char __v16qi __attribute__((__vector_size__(16)));
typedef signed char __v16qs __attribute__((__vector_size__(16)));
typedef unsigned char __v16qu __attribute__((__vector_size__(16)));

#define _MM_SHUFFLE2(x, y) (((x) << 1) | (y))

/* The bits of one type as another. */
__x86_fn __m128 _mm_castpd_ps(__m128d __a) { return (__m128)__a; }
__x86_fn __m128i _mm_castpd_si128(__m128d __a) { return (__m128i)__a; }
__x86_fn __m128d _mm_castps_pd(__m128 __a) { return (__m128d)__a; }
__x86_fn __m128i _mm_castps_si128(__m128 __a) { return (__m128i)__a; }
__x86_fn __m128 _mm_castsi128_ps(__m128i __a) { return (__m128)__a; }
__x86_fn __m128d _mm_castsi128_pd(__m128i __a) { return (__m128d)__a; }

/* Making, loading and storing doubles. */
__x86_fn __m128d _mm_setzero_pd(void) { return (__m128d){0, 0}; }
__x86_fn __m128d _mm_undefined_pd(void) { return (__m128d){0, 0}; }
__x86_fn __m128d _mm_set_sd(double __a) { return (__m128d){__a, 0}; }
__x86_fn __m128d _mm_set1_pd(double __a) { return (__m128d){__a, __a}; }
__x86_fn __m128d _mm_set_pd(double __b, double __a) { return (__m128d){__a, __b}; }
__x86_fn __m128d _mm_setr_pd(double __a, double __b) { return (__m128d){__a, __b}; }
__x86_fn __m128d _mm_load_pd(const double *__p) { return *(const __m128d *)__p; }
__x86_fn __m128d _mm_loadu_pd(const double *__p) { return *(const __m128d_u *)__p; }
__x86_fn __m128d _mm_load_sd(const double *__p) { return (__m128d){*__p, 0}; }
__x86_fn __m128d _mm_load1_pd(const double *__p) { double __a = *__p; return (__m128d){__a, __a}; }
__x86_fn __m128d _mm_loadr_pd(const double *__p) { return __builtin_andoc_insn(__m128d, "shufpd $1, %0, %0", *(const __m128d *)__p); }
__x86_fn __m128d _mm_loadh_pd(__m128d __a, const double *__p) { return __builtin_andoc_load_insn(__m128d, "movhpd %1, %0", *__p, __a); }
__x86_fn __m128d _mm_loadl_pd(__m128d __a, const double *__p) { return __builtin_andoc_load_insn(__m128d, "movlpd %1, %0", *__p, __a); }
__x86_fn void _mm_store_pd(double *__p, __m128d __a) { *(__m128d *)__p = __a; }
__x86_fn void _mm_storeu_pd(double *__p, __m128d __a) { *(__m128d_u *)__p = __a; }
__x86_fn void _mm_store_sd(double *__p, __m128d __a) { *__p = __a[0]; }
__x86_fn void _mm_storeh_pd(double *__p, __m128d __a) { __builtin_andoc_store_insn("movhpd %1, %0", *__p, __a); }
__x86_fn void _mm_store1_pd(double *__p, __m128d __a) { *(__m128d *)__p = __builtin_andoc_insn(__m128d, "unpcklpd %0, %0", __a); }
__x86_fn void _mm_storer_pd(double *__p, __m128d __a) { *(__m128d *)__p = __builtin_andoc_insn(__m128d, "shufpd $1, %0, %0", __a); }
__x86_fn void _mm_stream_pd(double *__p, __m128d __a) { __builtin_andoc_store_insn("movntpd %1, %0", *(__m128d *)__p, __a); }
#define _mm_set_pd1 _mm_set1_pd
#define _mm_load_pd1 _mm_load1_pd
#define _mm_store_pd1 _mm_store1_pd
#define _mm_storel_pd _mm_store_sd
__x86_fn double _mm_cvtsd_f64(__m128d __a) { return __a[0]; }

/* Arithmetic on doubles. */
__x86_fn __m128d _mm_add_pd(__m128d __a, __m128d __b) { return __a + __b; }
__x86_fn __m128d _mm_sub_pd(__m128d __a, __m128d __b) { return __a - __b; }
__x86_fn __m128d _mm_mul_pd(__m128d __a, __m128d __b) { return __a * __b; }
__x86_fn __m128d _mm_div_pd(__m128d __a, __m128d __b) { return __a / __b; }
__x86_fn __m128d _mm_sqrt_pd(__m128d __a) { return __builtin_andoc_insn(__m128d, "{m}sqrtpd %1, %0", __a); }
__x86_fn __m128d _mm_min_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}minpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_max_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}maxpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_add_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}addsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_sub_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}subsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_mul_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}mulsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_div_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}divsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_min_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}minsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_max_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}maxsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_sqrt_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}sqrtsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_and_pd(__m128d __a, __m128d __b) { return (__m128d)((__m128i)__a & (__m128i)__b); }
__x86_fn __m128d _mm_andnot_pd(__m128d __a, __m128d __b) { return (__m128d)(~(__m128i)__a & (__m128i)__b); }
__x86_fn __m128d _mm_or_pd(__m128d __a, __m128d __b) { return (__m128d)((__m128i)__a | (__m128i)__b); }
__x86_fn __m128d _mm_xor_pd(__m128d __a, __m128d __b) { return (__m128d)((__m128i)__a ^ (__m128i)__b); }

#define _mm_shuffle_pd(a, b, n) __builtin_andoc_insn(__m128d, "{m}shufpd %3, %2, %0", (__m128d)(a), (__m128d)(b), (n))
__x86_fn __m128d _mm_move_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "movsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_unpackhi_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}unpckhpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_unpacklo_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}unpcklpd %2, %0", __a, __b); }
__x86_fn int _mm_movemask_pd(__m128d __a) { return __builtin_andoc_insn(int, "movmskpd %1, %0", __a); }

/* Comparisons of doubles. */
__x86_fn __m128d _mm_cmpeq_pd(__m128d __a, __m128d __b) { return (__m128d)(__a == __b); }
__x86_fn __m128d _mm_cmplt_pd(__m128d __a, __m128d __b) { return (__m128d)(__a < __b); }
__x86_fn __m128d _mm_cmple_pd(__m128d __a, __m128d __b) { return (__m128d)(__a <= __b); }
__x86_fn __m128d _mm_cmpgt_pd(__m128d __a, __m128d __b) { return (__m128d)(__a > __b); }
__x86_fn __m128d _mm_cmpge_pd(__m128d __a, __m128d __b) { return (__m128d)(__a >= __b); }
__x86_fn __m128d _mm_cmpneq_pd(__m128d __a, __m128d __b) { return (__m128d)(__a != __b); }
__x86_fn __m128d _mm_cmpnlt_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}cmpnltpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpnle_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}cmpnlepd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpord_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}cmpordpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpunord_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m}cmpunordpd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpeq_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}cmpeqsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmplt_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}cmpltsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmple_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}cmplesd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpneq_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}cmpneqsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpnlt_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}cmpnltsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpnle_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}cmpnlesd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpord_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}cmpordsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpunord_sd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(__m128d, "{m8}cmpunordsd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cmpngt_pd(__m128d __a, __m128d __b) { return _mm_cmpnlt_pd(__b, __a); }
__x86_fn __m128d _mm_cmpnge_pd(__m128d __a, __m128d __b) { return _mm_cmpnle_pd(__b, __a); }
__x86_fn __m128d _mm_cmpgt_sd(__m128d __a, __m128d __b) { return _mm_move_sd(__a, _mm_cmplt_sd(__b, __a)); }
__x86_fn __m128d _mm_cmpge_sd(__m128d __a, __m128d __b) { return _mm_move_sd(__a, _mm_cmple_sd(__b, __a)); }
__x86_fn __m128d _mm_cmpngt_sd(__m128d __a, __m128d __b) { return _mm_move_sd(__a, _mm_cmpnlt_sd(__b, __a)); }
__x86_fn __m128d _mm_cmpnge_sd(__m128d __a, __m128d __b) { return _mm_move_sd(__a, _mm_cmpnle_sd(__b, __a)); }
__x86_fn int _mm_comieq_sd(__m128d __a, __m128d __b) { return __a[0] == __b[0]; }
__x86_fn int _mm_comilt_sd(__m128d __a, __m128d __b) { return __a[0] < __b[0]; }
__x86_fn int _mm_comile_sd(__m128d __a, __m128d __b) { return __a[0] <= __b[0]; }
__x86_fn int _mm_comigt_sd(__m128d __a, __m128d __b) { return __a[0] > __b[0]; }
__x86_fn int _mm_comige_sd(__m128d __a, __m128d __b) { return __a[0] >= __b[0]; }
__x86_fn int _mm_comineq_sd(__m128d __a, __m128d __b) { return __a[0] != __b[0]; }
#define _mm_ucomieq_sd _mm_comieq_sd
#define _mm_ucomilt_sd _mm_comilt_sd
#define _mm_ucomile_sd _mm_comile_sd
#define _mm_ucomigt_sd _mm_comigt_sd
#define _mm_ucomige_sd _mm_comige_sd
#define _mm_ucomineq_sd _mm_comineq_sd

/* Making, loading and storing integers. */
__x86_fn __m128i _mm_setzero_si128(void) { return (__m128i){0, 0}; }
__x86_fn __m128i _mm_undefined_si128(void) { return (__m128i){0, 0}; }
__x86_fn __m128i _mm_set_epi64x(long long __b, long long __a) { return (__m128i){__a, __b}; }
__x86_fn __m128i _mm_set_epi64(__m64 __b, __m64 __a) { return (__m128i){(long long)__a, (long long)__b}; }
__x86_fn __m128i _mm_set_epi32(int __d, int __c, int __b, int __a) { return (__m128i)(__v4si){__a, __b, __c, __d}; }
__x86_fn __m128i _mm_set_epi16(short __h, short __g, short __f, short __e, short __d, short __c, short __b, short __a) {
  return (__m128i)(__v8hi){__a, __b, __c, __d, __e, __f, __g, __h};
}
__x86_fn __m128i _mm_set_epi8(char __p, char __o, char __n, char __m, char __l, char __k, char __j, char __i,
                              char __h, char __g, char __f, char __e, char __d, char __c, char __b, char __a) {
  return (__m128i)(__v16qi){__a, __b, __c, __d, __e, __f, __g, __h, __i, __j, __k, __l, __m, __n, __o, __p};
}
__x86_fn __m128i _mm_setr_epi64(__m64 __a, __m64 __b) { return (__m128i){(long long)__a, (long long)__b}; }
__x86_fn __m128i _mm_setr_epi32(int __a, int __b, int __c, int __d) { return (__m128i)(__v4si){__a, __b, __c, __d}; }
__x86_fn __m128i _mm_setr_epi16(short __a, short __b, short __c, short __d, short __e, short __f, short __g, short __h) {
  return (__m128i)(__v8hi){__a, __b, __c, __d, __e, __f, __g, __h};
}
__x86_fn __m128i _mm_setr_epi8(char __a, char __b, char __c, char __d, char __e, char __f, char __g, char __h,
                               char __i, char __j, char __k, char __l, char __m, char __n, char __o, char __p) {
  return (__m128i)(__v16qi){__a, __b, __c, __d, __e, __f, __g, __h, __i, __j, __k, __l, __m, __n, __o, __p};
}
__x86_fn __m128i _mm_set1_epi64x(long long __a) { return (__m128i){__a, __a}; }
__x86_fn __m128i _mm_set1_epi64(__m64 __a) { return (__m128i){(long long)__a, (long long)__a}; }
__x86_fn __m128i _mm_set1_epi32(int __a) { return (__m128i)(__v4si){__a, __a, __a, __a}; }
__x86_fn __m128i _mm_set1_epi16(short __a) { return (__m128i)(__v8hi){__a, __a, __a, __a, __a, __a, __a, __a}; }
__x86_fn __m128i _mm_set1_epi8(char __a) {
  return (__m128i)(__v16qi){__a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a};
}
__x86_fn __m128i _mm_load_si128(const __m128i *__p) { return *__p; }
__x86_fn __m128i _mm_loadu_si128(const __m128i_u *__p) { return *__p; }
__x86_fn __m128i _mm_loadl_epi64(const __m128i_u *__p) { return (__m128i){*(const __x86_di *)__p, 0}; }
__x86_fn __m128i _mm_loadu_si64(const void *__p) { return (__m128i){*(const __x86_di *)__p, 0}; }
__x86_fn __m128i _mm_loadu_si32(const void *__p) { return (__m128i)(__v4si){*(const __x86_si *)__p, 0, 0, 0}; }
__x86_fn __m128i _mm_loadu_si16(const void *__p) { return (__m128i)(__v8hi){*(const __x86_hi *)__p, 0, 0, 0, 0, 0, 0, 0}; }
__x86_fn void _mm_store_si128(__m128i *__p, __m128i __a) { *__p = __a; }
__x86_fn void _mm_storeu_si128(__m128i_u *__p, __m128i __a) { *__p = __a; }
__x86_fn void _mm_storel_epi64(__m128i_u *__p, __m128i __a) { *(__x86_di *)__p = __a[0]; }
__x86_fn void _mm_storeu_si64(void *__p, __m128i __a) { *(__x86_di *)__p = __a[0]; }
__x86_fn void _mm_storeu_si32(void *__p, __m128i __a) { *(__x86_si *)__p = ((__v4si)__a)[0]; }
__x86_fn void _mm_storeu_si16(void *__p, __m128i __a) { *(__x86_hi *)__p = ((__v8hi)__a)[0]; }
__x86_fn void _mm_stream_si128(__m128i *__p, __m128i __a) { __builtin_andoc_store_insn("movntdq %1, %0", *__p, __a); }
__x86_fn void _mm_stream_si32(int *__p, int __a) { __builtin_andoc_store_insn("movnti %1, %0", *__p, __a); }
__x86_fn void _mm_stream_si64(long long *__p, long long __a) { __builtin_andoc_store_insn("movnti %1, %0", *__p, __a); }
__x86_fn void _mm_maskmoveu_si128(__m128i __a, __m128i __m, char *__p) {
  __asm__ __volatile__("maskmovdqu %1, %0" : : "x"(__a), "x"(__m), "D"(__p) : "memory");
}
__x86_fn __m128i _mm_move_epi64(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m8}movq %1, %0", __a); }
__x86_fn __m64 _mm_movepi64_pi64(__m128i __a) { return (__m64)__a[0]; }
__x86_fn __m128i _mm_movpi64_epi64(__m64 __a) { return (__m128i){(long long)__a, 0}; }

/* Arithmetic on integers. The types without a sign let sums wrap around. */
__x86_fn __m128i _mm_add_epi8(__m128i __a, __m128i __b) { return (__m128i)((__v16qu)__a + (__v16qu)__b); }
__x86_fn __m128i _mm_add_epi16(__m128i __a, __m128i __b) { return (__m128i)((__v8hu)__a + (__v8hu)__b); }
__x86_fn __m128i _mm_add_epi32(__m128i __a, __m128i __b) { return (__m128i)((__v4su)__a + (__v4su)__b); }
__x86_fn __m128i _mm_add_epi64(__m128i __a, __m128i __b) { return (__m128i)((__v2du)__a + (__v2du)__b); }
__x86_fn __m128i _mm_sub_epi8(__m128i __a, __m128i __b) { return (__m128i)((__v16qu)__a - (__v16qu)__b); }
__x86_fn __m128i _mm_sub_epi16(__m128i __a, __m128i __b) { return (__m128i)((__v8hu)__a - (__v8hu)__b); }
__x86_fn __m128i _mm_sub_epi32(__m128i __a, __m128i __b) { return (__m128i)((__v4su)__a - (__v4su)__b); }
__x86_fn __m128i _mm_sub_epi64(__m128i __a, __m128i __b) { return (__m128i)((__v2du)__a - (__v2du)__b); }
__x86_fn __m128i _mm_mullo_epi16(__m128i __a, __m128i __b) { return (__m128i)((__v8hu)__a * (__v8hu)__b); }
__x86_fn __m128i _mm_adds_epi8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}paddsb %2, %0", __a, __b); }
__x86_fn __m128i _mm_adds_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}paddsw %2, %0", __a, __b); }
__x86_fn __m128i _mm_adds_epu8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}paddusb %2, %0", __a, __b); }
__x86_fn __m128i _mm_adds_epu16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}paddusw %2, %0", __a, __b); }
__x86_fn __m128i _mm_subs_epi8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psubsb %2, %0", __a, __b); }
__x86_fn __m128i _mm_subs_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psubsw %2, %0", __a, __b); }
__x86_fn __m128i _mm_subs_epu8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psubusb %2, %0", __a, __b); }
__x86_fn __m128i _mm_subs_epu16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psubusw %2, %0", __a, __b); }
__x86_fn __m128i _mm_madd_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmaddwd %2, %0", __a, __b); }
__x86_fn __m128i _mm_mulhi_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmulhw %2, %0", __a, __b); }
__x86_fn __m128i _mm_mulhi_epu16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmulhuw %2, %0", __a, __b); }
__x86_fn __m128i _mm_mul_epu32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmuludq %2, %0", __a, __b); }
__x86_fn __m128i _mm_max_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmaxsw %2, %0", __a, __b); }
__x86_fn __m128i _mm_max_epu8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmaxub %2, %0", __a, __b); }
__x86_fn __m128i _mm_min_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pminsw %2, %0", __a, __b); }
__x86_fn __m128i _mm_min_epu8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pminub %2, %0", __a, __b); }
__x86_fn __m128i _mm_avg_epu8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pavgb %2, %0", __a, __b); }
__x86_fn __m128i _mm_avg_epu16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pavgw %2, %0", __a, __b); }
__x86_fn __m128i _mm_sad_epu8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psadbw %2, %0", __a, __b); }
__x86_fn __m64 _mm_mul_su32(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pmuludq %2, %0", __a, __b); }
__x86_fn __m128i _mm_and_si128(__m128i __a, __m128i __b) { return __a & __b; }
__x86_fn __m128i _mm_andnot_si128(__m128i __a, __m128i __b) { return ~__a & __b; }
__x86_fn __m128i _mm_or_si128(__m128i __a, __m128i __b) { return __a | __b; }
__x86_fn __m128i _mm_xor_si128(__m128i __a, __m128i __b) { return __a ^ __b; }
__x86_fn __m128i _mm_cmpeq_epi8(__m128i __a, __m128i __b) { return (__m128i)((__v16qs)__a == (__v16qs)__b); }
__x86_fn __m128i _mm_cmpeq_epi16(__m128i __a, __m128i __b) { return (__m128i)((__v8hi)__a == (__v8hi)__b); }
__x86_fn __m128i _mm_cmpeq_epi32(__m128i __a, __m128i __b) { return (__m128i)((__v4si)__a == (__v4si)__b); }
__x86_fn __m128i _mm_cmplt_epi8(__m128i __a, __m128i __b) { return (__m128i)((__v16qs)__a < (__v16qs)__b); }
__x86_fn __m128i _mm_cmplt_epi16(__m128i __a, __m128i __b) { return (__m128i)((__v8hi)__a < (__v8hi)__b); }
__x86_fn __m128i _mm_cmplt_epi32(__m128i __a, __m128i __b) { return (__m128i)((__v4si)__a < (__v4si)__b); }
__x86_fn __m128i _mm_cmpgt_epi8(__m128i __a, __m128i __b) { return (__m128i)((__v16qs)__a > (__v16qs)__b); }
__x86_fn __m128i _mm_cmpgt_epi16(__m128i __a, __m128i __b) { return (__m128i)((__v8hi)__a > (__v8hi)__b); }
__x86_fn __m128i _mm_cmpgt_epi32(__m128i __a, __m128i __b) { return (__m128i)((__v4si)__a > (__v4si)__b); }

/* Shifts. A count beyond the width gives 0, or the sign; C has no value for it. */
__x86_fn __m128i _mm_sll_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psllw %2, %0", __a, __b); }
__x86_fn __m128i _mm_sll_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pslld %2, %0", __a, __b); }
__x86_fn __m128i _mm_sll_epi64(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psllq %2, %0", __a, __b); }
__x86_fn __m128i _mm_srl_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psrlw %2, %0", __a, __b); }
__x86_fn __m128i _mm_srl_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psrld %2, %0", __a, __b); }
__x86_fn __m128i _mm_srl_epi64(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psrlq %2, %0", __a, __b); }
__x86_fn __m128i _mm_sra_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psraw %2, %0", __a, __b); }
__x86_fn __m128i _mm_sra_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}psrad %2, %0", __a, __b); }
__x86_fn __m128i _mm_slli_epi16(__m128i __a, int __n) { return (unsigned)__n > 15 ? (__m128i){0, 0} : (__m128i)((__v8hu)__a << __n); }
__x86_fn __m128i _mm_slli_epi32(__m128i __a, int __n) { return (unsigned)__n > 31 ? (__m128i){0, 0} : (__m128i)((__v4su)__a << __n); }
__x86_fn __m128i _mm_slli_epi64(__m128i __a, int __n) { return (unsigned)__n > 63 ? (__m128i){0, 0} : (__m128i)((__v2du)__a << __n); }
__x86_fn __m128i _mm_srli_epi16(__m128i __a, int __n) { return (unsigned)__n > 15 ? (__m128i){0, 0} : (__m128i)((__v8hu)__a >> __n); }
__x86_fn __m128i _mm_srli_epi32(__m128i __a, int __n) { return (unsigned)__n > 31 ? (__m128i){0, 0} : (__m128i)((__v4su)__a >> __n); }
__x86_fn __m128i _mm_srli_epi64(__m128i __a, int __n) { return (unsigned)__n > 63 ? (__m128i){0, 0} : (__m128i)((__v2du)__a >> __n); }
__x86_fn __m128i _mm_srai_epi16(__m128i __a, int __n) { return (__m128i)((__v8hi)__a >> ((unsigned)__n > 15 ? 15 : __n)); }
__x86_fn __m128i _mm_srai_epi32(__m128i __a, int __n) { return (__m128i)((__v4si)__a >> ((unsigned)__n > 31 ? 31 : __n)); }
#define _mm_slli_si128(a, n) __builtin_andoc_insn(__m128i, "pslldq %2, %0", (__m128i)(a), (n))
#define _mm_srli_si128(a, n) __builtin_andoc_insn(__m128i, "psrldq %2, %0", (__m128i)(a), (n))
#define _mm_bslli_si128 _mm_slli_si128
#define _mm_bsrli_si128 _mm_srli_si128

/* Shuffling. */
#define _mm_shuffle_epi32(a, n) __builtin_andoc_insn(__m128i, "{m}pshufd %2, %1, %0", (__m128i)(a), (n))
#define _mm_shufflehi_epi16(a, n) __builtin_andoc_insn(__m128i, "{m}pshufhw %2, %1, %0", (__m128i)(a), (n))
#define _mm_shufflelo_epi16(a, n) __builtin_andoc_insn(__m128i, "{m}pshuflw %2, %1, %0", (__m128i)(a), (n))
#define _mm_extract_epi16(a, n) ((int)(unsigned short)((__v8hi)(__m128i)(a))[(n) & 7])
/* The variable keeps a constant b in a register. */
#define _mm_insert_epi16(a, b, n) \
  __extension__({ int __t = (b); __builtin_andoc_insn(__m128i, "pinsrw %3, %2, %0", (__m128i)(a), __t, (n) & 7); })
__x86_fn __m128i _mm_packs_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}packsswb %2, %0", __a, __b); }
__x86_fn __m128i _mm_packs_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}packssdw %2, %0", __a, __b); }
__x86_fn __m128i _mm_packus_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}packuswb %2, %0", __a, __b); }
__x86_fn __m128i _mm_unpackhi_epi8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}punpckhbw %2, %0", __a, __b); }
__x86_fn __m128i _mm_unpackhi_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}punpckhwd %2, %0", __a, __b); }
__x86_fn __m128i _mm_unpackhi_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}punpckhdq %2, %0", __a, __b); }
__x86_fn __m128i _mm_unpackhi_epi64(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}punpckhqdq %2, %0", __a, __b); }
__x86_fn __m128i _mm_unpacklo_epi8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}punpcklbw %2, %0", __a, __b); }
__x86_fn __m128i _mm_unpacklo_epi16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}punpcklwd %2, %0", __a, __b); }
__x86_fn __m128i _mm_unpacklo_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}punpckldq %2, %0", __a, __b); }
__x86_fn __m128i _mm_unpacklo_epi64(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}punpcklqdq %2, %0", __a, __b); }
__x86_fn int _mm_movemask_epi8(__m128i __a) { return __builtin_andoc_insn(int, "pmovmskb %1, %0", __a); }

/* Conversions. A number that does not fit gives 0x80000000, which C does not promise. */
__x86_fn __m128i _mm_cvtsi32_si128(int __a) { return (__m128i)(__v4si){__a, 0, 0, 0}; }
__x86_fn __m128i _mm_cvtsi64_si128(long long __a) { return (__m128i){__a, 0}; }
__x86_fn int _mm_cvtsi128_si32(__m128i __a) { return ((__v4si)__a)[0]; }
__x86_fn long long _mm_cvtsi128_si64(__m128i __a) { return __a[0]; }
__x86_fn __m128d _mm_cvtepi32_pd(__m128i __a) { return __builtin_andoc_insn(__m128d, "{m8}cvtdq2pd %1, %0", __a); }
__x86_fn __m128 _mm_cvtepi32_ps(__m128i __a) { return __builtin_andoc_insn(__m128, "{m}cvtdq2ps %1, %0", __a); }
__x86_fn __m128i _mm_cvtpd_epi32(__m128d __a) { return __builtin_andoc_insn(__m128i, "{m}cvtpd2dq %1, %0", __a); }
__x86_fn __m128i _mm_cvttpd_epi32(__m128d __a) { return __builtin_andoc_insn(__m128i, "{m}cvttpd2dq %1, %0", __a); }
__x86_fn __m128 _mm_cvtpd_ps(__m128d __a) { return __builtin_andoc_insn(__m128, "{m}cvtpd2ps %1, %0", __a); }
__x86_fn __m128i _mm_cvtps_epi32(__m128 __a) { return __builtin_andoc_insn(__m128i, "{m}cvtps2dq %1, %0", __a); }
__x86_fn __m128i _mm_cvttps_epi32(__m128 __a) { return __builtin_andoc_insn(__m128i, "{m}cvttps2dq %1, %0", __a); }
__x86_fn __m128d _mm_cvtps_pd(__m128 __a) { return __builtin_andoc_insn(__m128d, "{m8}cvtps2pd %1, %0", __a); }
__x86_fn int _mm_cvtsd_si32(__m128d __a) { return __builtin_andoc_insn(int, "{m8}cvtsd2si %1, %0", __a); }
__x86_fn int _mm_cvttsd_si32(__m128d __a) { return __builtin_andoc_insn(int, "{m8}cvttsd2si %1, %0", __a); }
__x86_fn long long _mm_cvtsd_si64(__m128d __a) { return __builtin_andoc_insn(long long, "{m8}cvtsd2si %1, %0", __a); }
__x86_fn long long _mm_cvttsd_si64(__m128d __a) { return __builtin_andoc_insn(long long, "{m8}cvttsd2si %1, %0", __a); }
__x86_fn __m128 _mm_cvtsd_ss(__m128 __a, __m128d __b) { return __builtin_andoc_insn(__m128, "{m8}cvtsd2ss %2, %0", __a, __b); }
__x86_fn __m128d _mm_cvtss_sd(__m128d __a, __m128 __b) { return __builtin_andoc_insn(__m128d, "{m4}cvtss2sd %2, %0", __a, __b); }
__x86_fn __m128d _mm_cvtsi32_sd(__m128d __a, int __b) { return __builtin_andoc_insn(__m128d, "cvtsi2sdl %2, %0", __a, __b); }
__x86_fn __m128d _mm_cvtsi64_sd(__m128d __a, long long __b) { return __builtin_andoc_insn(__m128d, "cvtsi2sdq %2, %0", __a, __b); }
#define _mm_cvtsi64x_si128 _mm_cvtsi64_si128
#define _mm_cvtsi128_si64x _mm_cvtsi128_si64
#define _mm_cvtsd_si64x _mm_cvtsd_si64
#define _mm_cvttsd_si64x _mm_cvttsd_si64
#define _mm_cvtsi64x_sd _mm_cvtsi64_sd
__x86_fn __m64 _mm_cvtpd_pi32(__m128d __a) { return __builtin_andoc_insn(__m64, "cvtpd2dq %1, %0", __a); }
__x86_fn __m64 _mm_cvttpd_pi32(__m128d __a) { return __builtin_andoc_insn(__m64, "cvttpd2dq %1, %0", __a); }
__x86_fn __m128d _mm_cvtpi32_pd(__m64 __a) { return __builtin_andoc_insn(__m128d, "cvtdq2pd %1, %0", __a); }

__x86_fn void _mm_clflush(const void *__p) { __asm__ __volatile__("clflush %0" : : "m"(*(const char *)__p) : "memory"); }
__x86_fn void _mm_lfence(void) { __asm__ __volatile__("lfence" : : : "memory"); }
__x86_fn void _mm_mfence(void) { __asm__ __volatile__("mfence" : : : "memory"); }
#define _mm_cmp_pd(a, b, n) __builtin_andoc_insn(__m128d, "{mu}vcmppd %3, %2, %1, %0", (__m128d)(a), (__m128d)(b), (n))
#define _mm_cmp_sd(a, b, n) __builtin_andoc_insn(__m128d, "{m8}vcmpsd %3, %2, %1, %0", (__m128d)(a), (__m128d)(b), (n))

#endif
