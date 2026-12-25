/* avxintrin.h - AVX: vectors of 32 bytes. */
#ifndef _AVXINTRIN_H_INCLUDED
#define _AVXINTRIN_H_INCLUDED
#include <smmintrin.h>

typedef float __m256 __attribute__((__vector_size__(32), __may_alias__));
typedef double __m256d __attribute__((__vector_size__(32), __may_alias__));
typedef long long __m256i __attribute__((__vector_size__(32), __may_alias__));
typedef float __m256_u __attribute__((__vector_size__(32), __may_alias__, __aligned__(1)));
typedef double __m256d_u __attribute__((__vector_size__(32), __may_alias__, __aligned__(1)));
typedef long long __m256i_u __attribute__((__vector_size__(32), __may_alias__, __aligned__(1)));
typedef float __v8sf __attribute__((__vector_size__(32)));
typedef double __v4df __attribute__((__vector_size__(32)));
typedef long long __v4di __attribute__((__vector_size__(32)));
typedef unsigned long long __v4du __attribute__((__vector_size__(32)));
typedef int __v8si __attribute__((__vector_size__(32)));
typedef unsigned __v8su __attribute__((__vector_size__(32)));
typedef short __v16hi __attribute__((__vector_size__(32)));
typedef unsigned short __v16hu __attribute__((__vector_size__(32)));
typedef char __v32qi __attribute__((__vector_size__(32)));
typedef signed char __v32qs __attribute__((__vector_size__(32)));
typedef unsigned char __v32qu __attribute__((__vector_size__(32)));

/* The registers' upper halves. */
__x86_fn void _mm256_zeroupper(void) { __asm__ __volatile__("vzeroupper"); }
__x86_fn void _mm256_zeroall(void) {
  __asm__ __volatile__("vzeroall" : : : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
                       "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
}

/* The bits of one type as another. */
__x86_fn __m256d _mm256_castps_pd(__m256 __a) { return (__m256d)__a; }
__x86_fn __m256i _mm256_castps_si256(__m256 __a) { return (__m256i)__a; }
__x86_fn __m256 _mm256_castpd_ps(__m256d __a) { return (__m256)__a; }
__x86_fn __m256i _mm256_castpd_si256(__m256d __a) { return (__m256i)__a; }
__x86_fn __m256 _mm256_castsi256_ps(__m256i __a) { return (__m256)__a; }
__x86_fn __m256d _mm256_castsi256_pd(__m256i __a) { return (__m256d)__a; }
__x86_fn __m128 _mm256_castps256_ps128(__m256 __a) { return __builtin_shufflevector(__a, __a, 0, 1, 2, 3); }
__x86_fn __m256 _mm256_castps128_ps256(__m128 __a) { return __builtin_shufflevector(__a, __a, 0, 1, 2, 3, -1, -1, -1, -1); }
__x86_fn __m256 _mm256_zextps128_ps256(__m128 __a) { return __builtin_shufflevector(__a, (__m128){0}, 0, 1, 2, 3, 4, 5, 6, 7); }
__x86_fn __m128d _mm256_castpd256_pd128(__m256d __a) { return __builtin_shufflevector(__a, __a, 0, 1); }
__x86_fn __m256d _mm256_castpd128_pd256(__m128d __a) { return __builtin_shufflevector(__a, __a, 0, 1, -1, -1); }
__x86_fn __m256d _mm256_zextpd128_pd256(__m128d __a) { return __builtin_shufflevector(__a, (__m128d){0}, 0, 1, 2, 3); }
__x86_fn __m128i _mm256_castsi256_si128(__m256i __a) { return __builtin_shufflevector(__a, __a, 0, 1); }
__x86_fn __m256i _mm256_castsi128_si256(__m128i __a) { return __builtin_shufflevector(__a, __a, 0, 1, -1, -1); }
__x86_fn __m256i _mm256_zextsi128_si256(__m128i __a) { return __builtin_shufflevector(__a, (__m128i){0}, 0, 1, 2, 3); }

/* Making vectors. */
__x86_fn __m256 _mm256_setzero_ps(void) { return (__m256){0}; }
__x86_fn __m256 _mm256_undefined_ps(void) { return (__m256){0}; }
__x86_fn __m256d _mm256_setzero_pd(void) { return (__m256d){0}; }
__x86_fn __m256d _mm256_undefined_pd(void) { return (__m256d){0}; }
__x86_fn __m256i _mm256_setzero_si256(void) { return (__m256i){0}; }
__x86_fn __m256i _mm256_undefined_si256(void) { return (__m256i){0}; }
__x86_fn __m256 _mm256_set_ps(float __h, float __g, float __f, float __e, float __d, float __c, float __b, float __a) {
  return (__m256){__a, __b, __c, __d, __e, __f, __g, __h};
}
__x86_fn __m256 _mm256_setr_ps(float __a, float __b, float __c, float __d, float __e, float __f, float __g, float __h) {
  return (__m256){__a, __b, __c, __d, __e, __f, __g, __h};
}
__x86_fn __m256 _mm256_set1_ps(float __a) { return (__m256){__a, __a, __a, __a, __a, __a, __a, __a}; }
__x86_fn __m256d _mm256_set_pd(double __d, double __c, double __b, double __a) {
  return (__m256d){__a, __b, __c, __d};
}
__x86_fn __m256d _mm256_setr_pd(double __a, double __b, double __c, double __d) {
  return (__m256d){__a, __b, __c, __d};
}
__x86_fn __m256d _mm256_set1_pd(double __a) { return (__m256d){__a, __a, __a, __a}; }
__x86_fn __m256i _mm256_set_epi64x(long long __d, long long __c, long long __b, long long __a) {
  return (__m256i){__a, __b, __c, __d};
}
__x86_fn __m256i _mm256_setr_epi64x(long long __a, long long __b, long long __c, long long __d) {
  return (__m256i){__a, __b, __c, __d};
}
__x86_fn __m256i _mm256_set1_epi64x(long long __a) { return (__m256i){__a, __a, __a, __a}; }
__x86_fn __m256i _mm256_set_epi32(int __h, int __g, int __f, int __e, int __d, int __c, int __b, int __a) {
  return (__m256i)(__v8si){__a, __b, __c, __d, __e, __f, __g, __h};
}
__x86_fn __m256i _mm256_setr_epi32(int __a, int __b, int __c, int __d, int __e, int __f, int __g, int __h) {
  return (__m256i)(__v8si){__a, __b, __c, __d, __e, __f, __g, __h};
}
__x86_fn __m256i _mm256_set1_epi32(int __a) { return (__m256i)(__v8si){__a, __a, __a, __a, __a, __a, __a, __a}; }
__x86_fn __m256i _mm256_set_epi16(short __p, short __o, short __n, short __m, short __l, short __k, short __j, short __i,
    short __h, short __g, short __f, short __e, short __d, short __c, short __b, short __a) {
  return (__m256i)(__v16hi){__a, __b, __c, __d, __e, __f, __g, __h, __i, __j, __k, __l, __m, __n, __o, __p};
}
__x86_fn __m256i _mm256_setr_epi16(short __a, short __b, short __c, short __d, short __e, short __f, short __g, short __h,
    short __i, short __j, short __k, short __l, short __m, short __n, short __o, short __p) {
  return (__m256i)(__v16hi){__a, __b, __c, __d, __e, __f, __g, __h, __i, __j, __k, __l, __m, __n, __o, __p};
}
__x86_fn __m256i _mm256_set1_epi16(short __a) { return (__m256i)(__v16hi){__a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a}; }
__x86_fn __m256i _mm256_set_epi8(char __af, char __ae, char __ad, char __ac, char __ab, char __aa, char __z, char __y,
    char __x, char __w, char __v, char __u, char __t, char __s, char __r, char __q, char __p,
    char __o, char __n, char __m, char __l, char __k, char __j, char __i, char __h, char __g,
    char __f, char __e, char __d, char __c, char __b, char __a) {
  return (__m256i)(__v32qi){__a, __b, __c, __d, __e, __f, __g, __h, __i, __j, __k, __l, __m, __n, __o, __p, __q, __r, __s, __t, __u, __v, __w, __x, __y, __z, __aa, __ab, __ac, __ad, __ae, __af};
}
__x86_fn __m256i _mm256_setr_epi8(char __a, char __b, char __c, char __d, char __e, char __f, char __g, char __h, char __i,
    char __j, char __k, char __l, char __m, char __n, char __o, char __p, char __q, char __r,
    char __s, char __t, char __u, char __v, char __w, char __x, char __y, char __z, char __aa,
    char __ab, char __ac, char __ad, char __ae, char __af) {
  return (__m256i)(__v32qi){__a, __b, __c, __d, __e, __f, __g, __h, __i, __j, __k, __l, __m, __n, __o, __p, __q, __r, __s, __t, __u, __v, __w, __x, __y, __z, __aa, __ab, __ac, __ad, __ae, __af};
}
__x86_fn __m256i _mm256_set1_epi8(char __a) { return (__m256i)(__v32qi){__a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a, __a}; }

/* Loads and stores. */
__x86_fn __m256 _mm256_load_ps(const float *__a) { return *(const __m256 *)__a; }
__x86_fn __m256 _mm256_loadu_ps(const float *__a) { return *(const __m256_u *)__a; }
__x86_fn void _mm256_store_ps(float *__a, __m256 __b) { *(__m256 *)__a = __b; }
__x86_fn void _mm256_storeu_ps(float *__a, __m256 __b) { *(__m256_u *)__a = __b; }
__x86_fn void _mm256_stream_ps(float *__a, __m256 __b) { __builtin_andoc_store_insn("vmovntps %1, %0", *(__m256 *)__a, __b); }
__x86_fn __m256d _mm256_load_pd(const double *__a) { return *(const __m256d *)__a; }
__x86_fn __m256d _mm256_loadu_pd(const double *__a) { return *(const __m256d_u *)__a; }
__x86_fn void _mm256_store_pd(double *__a, __m256d __b) { *(__m256d *)__a = __b; }
__x86_fn void _mm256_storeu_pd(double *__a, __m256d __b) { *(__m256d_u *)__a = __b; }
__x86_fn void _mm256_stream_pd(double *__a, __m256d __b) { __builtin_andoc_store_insn("vmovntpd %1, %0", *(__m256d *)__a, __b); }
__x86_fn __m256i _mm256_load_si256(const __m256i *__a) { return *__a; }
__x86_fn __m256i _mm256_loadu_si256(const __m256i_u *__a) { return *__a; }
__x86_fn __m256i _mm256_lddqu_si256(const __m256i_u *__a) { return *__a; }
__x86_fn void _mm256_store_si256(__m256i *__a, __m256i __b) { *__a = __b; }
__x86_fn void _mm256_storeu_si256(__m256i_u *__a, __m256i __b) { *__a = __b; }
__x86_fn void _mm256_stream_si256(__m256i *__a, __m256i __b) { __builtin_andoc_store_insn("vmovntdq %1, %0", *__a, __b); }
__x86_fn __m128 _mm_broadcast_ss(const float *__a) { float __t = *__a; return (__m128){__t, __t, __t, __t}; }
__x86_fn __m256 _mm256_broadcast_ss(const float *__a) { return _mm256_set1_ps(*__a); }
__x86_fn __m256d _mm256_broadcast_sd(const double *__a) { return _mm256_set1_pd(*__a); }
__x86_fn __m256 _mm256_broadcast_ps(const __m128 *__a) { return __builtin_andoc_load_insn(__m256, "vbroadcastf128 %1, %0", *(const __m128_u *)__a); }
__x86_fn __m256d _mm256_broadcast_pd(const __m128d *__a) { return __builtin_andoc_load_insn(__m256d, "vbroadcastf128 %1, %0", *(const __m128d_u *)__a); }
/* A masked store leaves the other lanes as they are, so the memory is an input too. */
__x86_fn __m256 _mm256_maskload_ps(const float *__a, __m256i __b) { return __builtin_andoc_load_insn(__m256, "vmaskmovps %1, %2, %0", *(const __m256_u *)__a, __b); }
__x86_fn void _mm256_maskstore_ps(float *__a, __m256i __b, __m256 __c) { __asm__("vmaskmovps %2, %1, %0" : "+m"(*(__m256_u *)__a) : "x"(__b), "x"(__c)); }
__x86_fn __m256d _mm256_maskload_pd(const double *__a, __m256i __b) { return __builtin_andoc_load_insn(__m256d, "vmaskmovpd %1, %2, %0", *(const __m256d_u *)__a, __b); }
__x86_fn void _mm256_maskstore_pd(double *__a, __m256i __b, __m256d __c) { __asm__("vmaskmovpd %2, %1, %0" : "+m"(*(__m256d_u *)__a) : "x"(__b), "x"(__c)); }
__x86_fn __m128 _mm_maskload_ps(const float *__a, __m128i __b) { return __builtin_andoc_load_insn(__m128, "vmaskmovps %1, %2, %0", *(const __m128_u *)__a, __b); }
__x86_fn void _mm_maskstore_ps(float *__a, __m128i __b, __m128 __c) { __asm__("vmaskmovps %2, %1, %0" : "+m"(*(__m128_u *)__a) : "x"(__b), "x"(__c)); }
__x86_fn __m128d _mm_maskload_pd(const double *__a, __m128i __b) { return __builtin_andoc_load_insn(__m128d, "vmaskmovpd %1, %2, %0", *(const __m128d_u *)__a, __b); }
__x86_fn void _mm_maskstore_pd(double *__a, __m128i __b, __m128d __c) { __asm__("vmaskmovpd %2, %1, %0" : "+m"(*(__m128d_u *)__a) : "x"(__b), "x"(__c)); }

/* Arithmetic. */
__x86_fn __m256 _mm256_add_ps(__m256 __a, __m256 __b) { return __a + __b; }
__x86_fn __m256 _mm256_sub_ps(__m256 __a, __m256 __b) { return __a - __b; }
__x86_fn __m256 _mm256_mul_ps(__m256 __a, __m256 __b) { return __a * __b; }
__x86_fn __m256 _mm256_div_ps(__m256 __a, __m256 __b) { return __a / __b; }
__x86_fn __m256 _mm256_min_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(__m256, "{mu}vminps %2, %1, %0", __a, __b); }
__x86_fn __m256 _mm256_max_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(__m256, "{mu}vmaxps %2, %1, %0", __a, __b); }
__x86_fn __m256 _mm256_addsub_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(__m256, "{mu}vaddsubps %2, %1, %0", __a, __b); }
__x86_fn __m256 _mm256_hadd_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(__m256, "{mu}vhaddps %2, %1, %0", __a, __b); }
__x86_fn __m256 _mm256_hsub_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(__m256, "{mu}vhsubps %2, %1, %0", __a, __b); }
__x86_fn __m256 _mm256_sqrt_ps(__m256 __a) { return __builtin_andoc_insn(__m256, "{mu}vsqrtps %1, %0", __a); }
__x86_fn __m256 _mm256_and_ps(__m256 __a, __m256 __b) { return (__m256)((__v4du)__a & (__v4du)__b); }
__x86_fn __m256 _mm256_andnot_ps(__m256 __a, __m256 __b) { return (__m256)(~(__v4du)__a & (__v4du)__b); }
__x86_fn __m256 _mm256_or_ps(__m256 __a, __m256 __b) { return (__m256)((__v4du)__a | (__v4du)__b); }
__x86_fn __m256 _mm256_xor_ps(__m256 __a, __m256 __b) { return (__m256)((__v4du)__a ^ (__v4du)__b); }
#define _mm256_round_ps(a, n) __builtin_andoc_insn(__m256, "{mu}vroundps %2, %1, %0", (__m256)(a), (n))
#define _mm256_floor_ps(a) _mm256_round_ps((a), _MM_FROUND_FLOOR)
#define _mm256_ceil_ps(a) _mm256_round_ps((a), _MM_FROUND_CEIL)
__x86_fn __m256d _mm256_add_pd(__m256d __a, __m256d __b) { return __a + __b; }
__x86_fn __m256d _mm256_sub_pd(__m256d __a, __m256d __b) { return __a - __b; }
__x86_fn __m256d _mm256_mul_pd(__m256d __a, __m256d __b) { return __a * __b; }
__x86_fn __m256d _mm256_div_pd(__m256d __a, __m256d __b) { return __a / __b; }
__x86_fn __m256d _mm256_min_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(__m256d, "{mu}vminpd %2, %1, %0", __a, __b); }
__x86_fn __m256d _mm256_max_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(__m256d, "{mu}vmaxpd %2, %1, %0", __a, __b); }
__x86_fn __m256d _mm256_addsub_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(__m256d, "{mu}vaddsubpd %2, %1, %0", __a, __b); }
__x86_fn __m256d _mm256_hadd_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(__m256d, "{mu}vhaddpd %2, %1, %0", __a, __b); }
__x86_fn __m256d _mm256_hsub_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(__m256d, "{mu}vhsubpd %2, %1, %0", __a, __b); }
__x86_fn __m256d _mm256_sqrt_pd(__m256d __a) { return __builtin_andoc_insn(__m256d, "{mu}vsqrtpd %1, %0", __a); }
__x86_fn __m256d _mm256_and_pd(__m256d __a, __m256d __b) { return (__m256d)((__v4du)__a & (__v4du)__b); }
__x86_fn __m256d _mm256_andnot_pd(__m256d __a, __m256d __b) { return (__m256d)(~(__v4du)__a & (__v4du)__b); }
__x86_fn __m256d _mm256_or_pd(__m256d __a, __m256d __b) { return (__m256d)((__v4du)__a | (__v4du)__b); }
__x86_fn __m256d _mm256_xor_pd(__m256d __a, __m256d __b) { return (__m256d)((__v4du)__a ^ (__v4du)__b); }
#define _mm256_round_pd(a, n) __builtin_andoc_insn(__m256d, "{mu}vroundpd %2, %1, %0", (__m256d)(a), (n))
#define _mm256_floor_pd(a) _mm256_round_pd((a), _MM_FROUND_FLOOR)
#define _mm256_ceil_pd(a) _mm256_round_pd((a), _MM_FROUND_CEIL)
__x86_fn __m256 _mm256_rcp_ps(__m256 __a) { return __builtin_andoc_insn(__m256, "{mu}vrcpps %1, %0", __a); }
__x86_fn __m256 _mm256_rsqrt_ps(__m256 __a) { return __builtin_andoc_insn(__m256, "{mu}vrsqrtps %1, %0", __a); }
#define _mm256_dp_ps(a, b, n) __builtin_andoc_insn(__m256, "{mu}vdpps %3, %2, %1, %0", (__m256)(a), (__m256)(b), (n))

/* Comparisons. The name says what holds, whether it holds if one operand is a
   NaN (unordered) or not (ordered), and whether a quiet NaN raises (signaling). */
#define _CMP_EQ_OQ 0x00
#define _CMP_LT_OS 0x01
#define _CMP_LE_OS 0x02
#define _CMP_UNORD_Q 0x03
#define _CMP_NEQ_UQ 0x04
#define _CMP_NLT_US 0x05
#define _CMP_NLE_US 0x06
#define _CMP_ORD_Q 0x07
#define _CMP_EQ_UQ 0x08
#define _CMP_NGE_US 0x09
#define _CMP_NGT_US 0x0a
#define _CMP_FALSE_OQ 0x0b
#define _CMP_NEQ_OQ 0x0c
#define _CMP_GE_OS 0x0d
#define _CMP_GT_OS 0x0e
#define _CMP_TRUE_UQ 0x0f
#define _CMP_EQ_OS 0x10
#define _CMP_LT_OQ 0x11
#define _CMP_LE_OQ 0x12
#define _CMP_UNORD_S 0x13
#define _CMP_NEQ_US 0x14
#define _CMP_NLT_UQ 0x15
#define _CMP_NLE_UQ 0x16
#define _CMP_ORD_S 0x17
#define _CMP_EQ_US 0x18
#define _CMP_NGE_UQ 0x19
#define _CMP_NGT_UQ 0x1a
#define _CMP_FALSE_OS 0x1b
#define _CMP_NEQ_OS 0x1c
#define _CMP_GE_OQ 0x1d
#define _CMP_GT_OQ 0x1e
#define _CMP_TRUE_US 0x1f
#define _mm256_cmp_ps(a, b, n) __builtin_andoc_insn(__m256, "{mu}vcmpps %3, %2, %1, %0", (__m256)(a), (__m256)(b), (n))
#define _mm256_cmp_pd(a, b, n) __builtin_andoc_insn(__m256d, "{mu}vcmppd %3, %2, %1, %0", (__m256d)(a), (__m256d)(b), (n))
#define _mm_cmp_ps(a, b, n) __builtin_andoc_insn(__m128, "{mu}vcmpps %3, %2, %1, %0", (__m128)(a), (__m128)(b), (n))
#define _mm_cmp_pd(a, b, n) __builtin_andoc_insn(__m128d, "{mu}vcmppd %3, %2, %1, %0", (__m128d)(a), (__m128d)(b), (n))
#define _mm_cmp_ss(a, b, n) __builtin_andoc_insn(__m128, "{m4}vcmpss %3, %2, %1, %0", (__m128)(a), (__m128)(b), (n))
#define _mm_cmp_sd(a, b, n) __builtin_andoc_insn(__m128d, "{m8}vcmpsd %3, %2, %1, %0", (__m128d)(a), (__m128d)(b), (n))
__x86_fn int _mm256_testz_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(int, "{mu}vtestps %2, %1; sete %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_testc_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(int, "{mu}vtestps %2, %1; setc %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_testnzc_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(int, "{mu}vtestps %2, %1; seta %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_testz_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(int, "{mu}vtestpd %2, %1; sete %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_testc_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(int, "{mu}vtestpd %2, %1; setc %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_testnzc_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(int, "{mu}vtestpd %2, %1; seta %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_testz_si256(__m256i __a, __m256i __b) { return __builtin_andoc_insn(int, "{mu}vptest %2, %1; sete %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_testc_si256(__m256i __a, __m256i __b) { return __builtin_andoc_insn(int, "{mu}vptest %2, %1; setc %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_testnzc_si256(__m256i __a, __m256i __b) { return __builtin_andoc_insn(int, "{mu}vptest %2, %1; seta %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm_testz_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(int, "{mu}vtestps %2, %1; sete %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm_testc_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(int, "{mu}vtestps %2, %1; setc %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm_testnzc_ps(__m128 __a, __m128 __b) { return __builtin_andoc_insn(int, "{mu}vtestps %2, %1; seta %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm_testz_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(int, "{mu}vtestpd %2, %1; sete %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm_testc_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(int, "{mu}vtestpd %2, %1; setc %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm_testnzc_pd(__m128d __a, __m128d __b) { return __builtin_andoc_insn(int, "{mu}vtestpd %2, %1; seta %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm256_movemask_ps(__m256 __a) { return __builtin_andoc_insn(int, "vmovmskps %1, %0", __a); }
__x86_fn int _mm256_movemask_pd(__m256d __a) { return __builtin_andoc_insn(int, "vmovmskpd %1, %0", __a); }

/* Shuffling. */
__x86_fn __m256 _mm256_unpackhi_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(__m256, "{mu}vunpckhps %2, %1, %0", __a, __b); }
__x86_fn __m256 _mm256_unpacklo_ps(__m256 __a, __m256 __b) { return __builtin_andoc_insn(__m256, "{mu}vunpcklps %2, %1, %0", __a, __b); }
#define _mm256_shuffle_ps(a, b, n) __builtin_andoc_insn(__m256, "{mu}vshufps %3, %2, %1, %0", (__m256)(a), (__m256)(b), (n))
#define _mm256_blend_ps(a, b, n) __builtin_andoc_insn(__m256, "{mu}vblendps %3, %2, %1, %0", (__m256)(a), (__m256)(b), (n))
__x86_fn __m256 _mm256_blendv_ps(__m256 __a, __m256 __b, __m256 __c) { return __builtin_andoc_insn(__m256, "vblendvps %3, %2, %1, %0", __a, __b, __c); }
#define _mm256_permute_ps(a, n) __builtin_andoc_insn(__m256, "{mu}vpermilps %2, %1, %0", (__m256)(a), (n))
__x86_fn __m256 _mm256_permutevar_ps(__m256 __a, __m256i __b) { return __builtin_andoc_insn(__m256, "{mu}vpermilps %2, %1, %0", __a, __b); }
#define _mm256_permute2f128_ps(a, b, n) __builtin_andoc_insn(__m256, "{mu}vperm2f128 %3, %2, %1, %0", (__m256)(a), (__m256)(b), (n))
#define _mm_permute_ps(a, n) __builtin_andoc_insn(__m128, "{mu}vpermilps %2, %1, %0", (__m128)(a), (n))
__x86_fn __m128 _mm_permutevar_ps(__m128 __a, __m128i __b) { return __builtin_andoc_insn(__m128, "{mu}vpermilps %2, %1, %0", __a, __b); }
#define _mm256_extractf128_ps(a, n) __builtin_andoc_insn(__m128, "vextractf128 %2, %1, %0", (__m256)(a), (n))
#define _mm256_insertf128_ps(a, b, n) __builtin_andoc_insn(__m256, "{mu}vinsertf128 %3, %2, %1, %0", (__m256)(a), (__m128)(b), (n))
__x86_fn __m256 _mm256_loadu2_m128(const float *__a, const float *__b) { return _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_loadu_ps(__b)), _mm_loadu_ps(__a), 1); }
__x86_fn void _mm256_storeu2_m128(float *__a, float *__b, __m256 __c) { _mm_storeu_ps(__b, _mm256_castps256_ps128(__c)); _mm_storeu_ps(__a, _mm256_extractf128_ps(__c, 1)); }
__x86_fn __m256 _mm256_set_m128(__m128 __a, __m128 __b) { return _mm256_insertf128_ps(_mm256_castps128_ps256(__b), __a, 1); }
__x86_fn __m256 _mm256_setr_m128(__m128 __a, __m128 __b) { return _mm256_set_m128(__b, __a); }
__x86_fn __m256d _mm256_unpackhi_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(__m256d, "{mu}vunpckhpd %2, %1, %0", __a, __b); }
__x86_fn __m256d _mm256_unpacklo_pd(__m256d __a, __m256d __b) { return __builtin_andoc_insn(__m256d, "{mu}vunpcklpd %2, %1, %0", __a, __b); }
#define _mm256_shuffle_pd(a, b, n) __builtin_andoc_insn(__m256d, "{mu}vshufpd %3, %2, %1, %0", (__m256d)(a), (__m256d)(b), (n))
#define _mm256_blend_pd(a, b, n) __builtin_andoc_insn(__m256d, "{mu}vblendpd %3, %2, %1, %0", (__m256d)(a), (__m256d)(b), (n))
__x86_fn __m256d _mm256_blendv_pd(__m256d __a, __m256d __b, __m256d __c) { return __builtin_andoc_insn(__m256d, "vblendvpd %3, %2, %1, %0", __a, __b, __c); }
#define _mm256_permute_pd(a, n) __builtin_andoc_insn(__m256d, "{mu}vpermilpd %2, %1, %0", (__m256d)(a), (n))
__x86_fn __m256d _mm256_permutevar_pd(__m256d __a, __m256i __b) { return __builtin_andoc_insn(__m256d, "{mu}vpermilpd %2, %1, %0", __a, __b); }
#define _mm256_permute2f128_pd(a, b, n) __builtin_andoc_insn(__m256d, "{mu}vperm2f128 %3, %2, %1, %0", (__m256d)(a), (__m256d)(b), (n))
#define _mm_permute_pd(a, n) __builtin_andoc_insn(__m128d, "{mu}vpermilpd %2, %1, %0", (__m128d)(a), (n))
__x86_fn __m128d _mm_permutevar_pd(__m128d __a, __m128i __b) { return __builtin_andoc_insn(__m128d, "{mu}vpermilpd %2, %1, %0", __a, __b); }
#define _mm256_extractf128_pd(a, n) __builtin_andoc_insn(__m128d, "vextractf128 %2, %1, %0", (__m256d)(a), (n))
#define _mm256_insertf128_pd(a, b, n) __builtin_andoc_insn(__m256d, "{mu}vinsertf128 %3, %2, %1, %0", (__m256d)(a), (__m128d)(b), (n))
__x86_fn __m256d _mm256_loadu2_m128d(const double *__a, const double *__b) { return _mm256_insertf128_pd(_mm256_castpd128_pd256(_mm_loadu_pd(__b)), _mm_loadu_pd(__a), 1); }
__x86_fn void _mm256_storeu2_m128d(double *__a, double *__b, __m256d __c) { _mm_storeu_pd(__b, _mm256_castpd256_pd128(__c)); _mm_storeu_pd(__a, _mm256_extractf128_pd(__c, 1)); }
__x86_fn __m256d _mm256_set_m128d(__m128d __a, __m128d __b) { return _mm256_insertf128_pd(_mm256_castpd128_pd256(__b), __a, 1); }
__x86_fn __m256d _mm256_setr_m128d(__m128d __a, __m128d __b) { return _mm256_set_m128d(__b, __a); }
__x86_fn __m256 _mm256_movehdup_ps(__m256 __a) { return __builtin_andoc_insn(__m256, "{mu}vmovshdup %1, %0", __a); }
__x86_fn __m256 _mm256_moveldup_ps(__m256 __a) { return __builtin_andoc_insn(__m256, "{mu}vmovsldup %1, %0", __a); }
__x86_fn __m256d _mm256_movedup_pd(__m256d __a) { return __builtin_andoc_insn(__m256d, "{mu}vmovddup %1, %0", __a); }
#define _mm256_permute2f128_si256(a, b, n) __builtin_andoc_insn(__m256i, "{mu}vperm2f128 %3, %2, %1, %0", (__m256i)(a), (__m256i)(b), (n))
#define _mm256_extractf128_si256(a, n) __builtin_andoc_insn(__m128i, "vextractf128 %2, %1, %0", (__m256i)(a), (n))
#define _mm256_insertf128_si256(a, b, n) __builtin_andoc_insn(__m256i, "{mu}vinsertf128 %3, %2, %1, %0", (__m256i)(a), (__m128i)(b), (n))
__x86_fn __m256i _mm256_loadu2_m128i(const __m128i_u *__a, const __m128i_u *__b) { return _mm256_insertf128_si256(_mm256_castsi128_si256(*__b), *__a, 1); }
__x86_fn void _mm256_storeu2_m128i(__m128i_u *__a, __m128i_u *__b, __m256i __c) { *__b = _mm256_castsi256_si128(__c); *__a = _mm256_extractf128_si256(__c, 1); }
__x86_fn __m256i _mm256_set_m128i(__m128i __a, __m128i __b) { return _mm256_insertf128_si256(_mm256_castsi128_si256(__b), __a, 1); }
__x86_fn __m256i _mm256_setr_m128i(__m128i __a, __m128i __b) { return _mm256_set_m128i(__b, __a); }
#define _mm256_extract_epi8(a, n) ((int)(unsigned char)((__v32qi)(__m256i)(a))[(n) & 31])
#define _mm256_insert_epi8(a, b, n) __extension__({ __v32qi __t = (__v32qi)(__m256i)(a); __t[(n) & 31] = (b); (__m256i)__t; })
#define _mm256_extract_epi16(a, n) ((int)(unsigned short)((__v16hi)(__m256i)(a))[(n) & 15])
#define _mm256_insert_epi16(a, b, n) __extension__({ __v16hi __t = (__v16hi)(__m256i)(a); __t[(n) & 15] = (b); (__m256i)__t; })
#define _mm256_extract_epi32(a, n) (((__v8si)(__m256i)(a))[(n) & 7])
#define _mm256_insert_epi32(a, b, n) __extension__({ __v8si __t = (__v8si)(__m256i)(a); __t[(n) & 7] = (b); (__m256i)__t; })
#define _mm256_extract_epi64(a, n) (((__v4di)(__m256i)(a))[(n) & 3])
#define _mm256_insert_epi64(a, b, n) __extension__({ __v4di __t = (__v4di)(__m256i)(a); __t[(n) & 3] = (b); (__m256i)__t; })

/* Conversions. */
__x86_fn __m256d _mm256_cvtepi32_pd(__m128i __a) { return __builtin_andoc_insn(__m256d, "{mu}vcvtdq2pd %1, %0", __a); }
__x86_fn __m256 _mm256_cvtepi32_ps(__m256i __a) { return __builtin_andoc_insn(__m256, "{mu}vcvtdq2ps %1, %0", __a); }
__x86_fn __m128 _mm256_cvtpd_ps(__m256d __a) { return __builtin_andoc_insn(__m128, "{mu}vcvtpd2psy %1, %0", __a); }
__x86_fn __m256d _mm256_cvtps_pd(__m128 __a) { return __builtin_andoc_insn(__m256d, "{mu}vcvtps2pd %1, %0", __a); }
__x86_fn __m256i _mm256_cvtps_epi32(__m256 __a) { return __builtin_andoc_insn(__m256i, "{mu}vcvtps2dq %1, %0", __a); }
__x86_fn __m256i _mm256_cvttps_epi32(__m256 __a) { return __builtin_andoc_insn(__m256i, "{mu}vcvttps2dq %1, %0", __a); }
__x86_fn __m128i _mm256_cvtpd_epi32(__m256d __a) { return __builtin_andoc_insn(__m128i, "{mu}vcvtpd2dqy %1, %0", __a); }
__x86_fn __m128i _mm256_cvttpd_epi32(__m256d __a) { return __builtin_andoc_insn(__m128i, "{mu}vcvttpd2dqy %1, %0", __a); }
__x86_fn float _mm256_cvtss_f32(__m256 __a) { return __a[0]; }
__x86_fn double _mm256_cvtsd_f64(__m256d __a) { return __a[0]; }
__x86_fn int _mm256_cvtsi256_si32(__m256i __a) { return ((__v8si)__a)[0]; }

#endif
