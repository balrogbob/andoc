/* smmintrin.h - SSE4.1 and SSE4.2. */
#ifndef _SMMINTRIN_H_INCLUDED
#define _SMMINTRIN_H_INCLUDED
#include <tmmintrin.h>
#include <popcntintrin.h>

__x86_fn __m128i _mm_mullo_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmulld %2, %0", __a, __b); }
__x86_fn __m128i _mm_mul_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmuldq %2, %0", __a, __b); }
__x86_fn __m128i _mm_min_epi8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pminsb %2, %0", __a, __b); }
__x86_fn __m128i _mm_max_epi8(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmaxsb %2, %0", __a, __b); }
__x86_fn __m128i _mm_min_epu16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pminuw %2, %0", __a, __b); }
__x86_fn __m128i _mm_max_epu16(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmaxuw %2, %0", __a, __b); }
__x86_fn __m128i _mm_min_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pminsd %2, %0", __a, __b); }
__x86_fn __m128i _mm_max_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmaxsd %2, %0", __a, __b); }
__x86_fn __m128i _mm_min_epu32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pminud %2, %0", __a, __b); }
__x86_fn __m128i _mm_max_epu32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}pmaxud %2, %0", __a, __b); }
__x86_fn __m128i _mm_packus_epi32(__m128i __a, __m128i __b) { return __builtin_andoc_insn(__m128i, "{m}packusdw %2, %0", __a, __b); }
__x86_fn __m128i _mm_cmpeq_epi64(__m128i __a, __m128i __b) { return (__m128i)(__a == __b); }
__x86_fn __m128i _mm_cmpgt_epi64(__m128i __a, __m128i __b) { return (__m128i)(__a > __b); }
__x86_fn __m128i _mm_minpos_epu16(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m}phminposuw %1, %0", __a); }
#define _mm_mpsadbw_epu8(a, b, n) __builtin_andoc_insn(__m128i, "{m}mpsadbw %3, %2, %0", (__m128i)(a), (__m128i)(b), (n))
#define _mm_dp_ps(a, b, n) __builtin_andoc_insn(__m128, "{m}dpps %3, %2, %0", (__m128)(a), (__m128)(b), (n))
#define _mm_dp_pd(a, b, n) __builtin_andoc_insn(__m128d, "{m}dppd %3, %2, %0", (__m128d)(a), (__m128d)(b), (n))
__x86_fn __m128i _mm_stream_load_si128(__m128i *__p) { return __builtin_andoc_load_insn(__m128i, "movntdqa %1, %0", *__p); }

/* ptest sets Z if a & b is 0 and C if ~a & b is 0. */
__x86_fn int _mm_testz_si128(__m128i __a, __m128i __b) { return __builtin_andoc_insn(int, "{m}ptest %2, %1; sete %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm_testc_si128(__m128i __a, __m128i __b) { return __builtin_andoc_insn(int, "{m}ptest %2, %1; setc %b0; movzbl %b0, %0", __a, __b); }
__x86_fn int _mm_testnzc_si128(__m128i __a, __m128i __b) { return __builtin_andoc_insn(int, "{m}ptest %2, %1; seta %b0; movzbl %b0, %0", __a, __b); }
#define _mm_test_all_zeros(a, mask) _mm_testz_si128((a), (mask))
#define _mm_test_all_ones(a) _mm_testc_si128((a), _mm_set1_epi32(-1))
#define _mm_test_mix_ones_zeros(a, mask) _mm_testnzc_si128((a), (mask))

/* Longer lanes, with the sign or with zeros. */
__x86_fn __m128i _mm_cvtepi8_epi16(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m8}pmovsxbw %1, %0", __a); }
__x86_fn __m128i _mm_cvtepi8_epi32(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m4}pmovsxbd %1, %0", __a); }
__x86_fn __m128i _mm_cvtepi8_epi64(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m2}pmovsxbq %1, %0", __a); }
__x86_fn __m128i _mm_cvtepi16_epi32(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m8}pmovsxwd %1, %0", __a); }
__x86_fn __m128i _mm_cvtepi16_epi64(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m4}pmovsxwq %1, %0", __a); }
__x86_fn __m128i _mm_cvtepi32_epi64(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m8}pmovsxdq %1, %0", __a); }
__x86_fn __m128i _mm_cvtepu8_epi16(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m8}pmovzxbw %1, %0", __a); }
__x86_fn __m128i _mm_cvtepu8_epi32(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m4}pmovzxbd %1, %0", __a); }
__x86_fn __m128i _mm_cvtepu8_epi64(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m2}pmovzxbq %1, %0", __a); }
__x86_fn __m128i _mm_cvtepu16_epi32(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m8}pmovzxwd %1, %0", __a); }
__x86_fn __m128i _mm_cvtepu16_epi64(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m4}pmovzxwq %1, %0", __a); }
__x86_fn __m128i _mm_cvtepu32_epi64(__m128i __a) { return __builtin_andoc_insn(__m128i, "{m8}pmovzxdq %1, %0", __a); }

/* Rounding. */
#define _MM_FROUND_TO_NEAREST_INT 0
#define _MM_FROUND_TO_NEG_INF 1
#define _MM_FROUND_TO_POS_INF 2
#define _MM_FROUND_TO_ZERO 3
#define _MM_FROUND_CUR_DIRECTION 4
#define _MM_FROUND_RAISE_EXC 0
#define _MM_FROUND_NO_EXC 8
#define _MM_FROUND_NINT (_MM_FROUND_TO_NEAREST_INT | _MM_FROUND_RAISE_EXC)
#define _MM_FROUND_FLOOR (_MM_FROUND_TO_NEG_INF | _MM_FROUND_RAISE_EXC)
#define _MM_FROUND_CEIL (_MM_FROUND_TO_POS_INF | _MM_FROUND_RAISE_EXC)
#define _MM_FROUND_TRUNC (_MM_FROUND_TO_ZERO | _MM_FROUND_RAISE_EXC)
#define _MM_FROUND_RINT (_MM_FROUND_CUR_DIRECTION | _MM_FROUND_RAISE_EXC)
#define _MM_FROUND_NEARBYINT (_MM_FROUND_CUR_DIRECTION | _MM_FROUND_NO_EXC)
#define _mm_round_ps(a, n) __builtin_andoc_insn(__m128, "{m}roundps %2, %1, %0", (__m128)(a), (n))
#define _mm_round_pd(a, n) __builtin_andoc_insn(__m128d, "{m}roundpd %2, %1, %0", (__m128d)(a), (n))
#define _mm_round_ss(a, b, n) __builtin_andoc_insn(__m128, "{m4}roundss %3, %2, %0", (__m128)(a), (__m128)(b), (n))
#define _mm_round_sd(a, b, n) __builtin_andoc_insn(__m128d, "{m8}roundsd %3, %2, %0", (__m128d)(a), (__m128d)(b), (n))
#define _mm_floor_ps(a) _mm_round_ps((a), _MM_FROUND_FLOOR)
#define _mm_floor_pd(a) _mm_round_pd((a), _MM_FROUND_FLOOR)
#define _mm_floor_ss(a, b) _mm_round_ss((a), (b), _MM_FROUND_FLOOR)
#define _mm_floor_sd(a, b) _mm_round_sd((a), (b), _MM_FROUND_FLOOR)
#define _mm_ceil_ps(a) _mm_round_ps((a), _MM_FROUND_CEIL)
#define _mm_ceil_pd(a) _mm_round_pd((a), _MM_FROUND_CEIL)
#define _mm_ceil_ss(a, b) _mm_round_ss((a), (b), _MM_FROUND_CEIL)
#define _mm_ceil_sd(a, b) _mm_round_sd((a), (b), _MM_FROUND_CEIL)

/* Choosing and moving lanes. The variable blends take their mask from xmm0. */
#define _mm_blend_epi16(a, b, n) __builtin_andoc_insn(__m128i, "{m}pblendw %3, %2, %0", (__m128i)(a), (__m128i)(b), (n))
#define _mm_blend_ps(a, b, n) __builtin_andoc_insn(__m128, "{m}blendps %3, %2, %0", (__m128)(a), (__m128)(b), (n))
#define _mm_blend_pd(a, b, n) __builtin_andoc_insn(__m128d, "{m}blendpd %3, %2, %0", (__m128d)(a), (__m128d)(b), (n))
__x86_fn __m128i _mm_blendv_epi8(__m128i __a, __m128i __b, __m128i __m) {
  __asm__("pblendvb %%xmm0, %1, %0" : "+x"(__a) : "x"(__b), "Yz"(__m));
  return __a;
}
__x86_fn __m128 _mm_blendv_ps(__m128 __a, __m128 __b, __m128 __m) {
  __asm__("blendvps %%xmm0, %1, %0" : "+x"(__a) : "x"(__b), "Yz"(__m));
  return __a;
}
__x86_fn __m128d _mm_blendv_pd(__m128d __a, __m128d __b, __m128d __m) {
  __asm__("blendvpd %%xmm0, %1, %0" : "+x"(__a) : "x"(__b), "Yz"(__m));
  return __a;
}
#define _mm_extract_epi8(a, n) ((int)(unsigned char)((__v16qi)(__m128i)(a))[(n) & 15])
#define _mm_extract_epi32(a, n) (((__v4si)(__m128i)(a))[(n) & 3])
#define _mm_extract_epi64(a, n) (((__v2di)(__m128i)(a))[(n) & 1])
#define _mm_extract_ps(a, n) (((__v4si)(__m128)(a))[(n) & 3])
#define _mm_insert_epi8(a, b, n) \
  __extension__({ int __t = (b); __builtin_andoc_insn(__m128i, "pinsrb %3, %2, %0", (__m128i)(a), __t, (n) & 15); })
#define _mm_insert_epi32(a, b, n) \
  __extension__({ int __t = (b); __builtin_andoc_insn(__m128i, "pinsrd %3, %2, %0", (__m128i)(a), __t, (n) & 3); })
#define _mm_insert_epi64(a, b, n) \
  __extension__({ long long __t = (b); __builtin_andoc_insn(__m128i, "pinsrq %3, %2, %0", (__m128i)(a), __t, (n) & 1); })
#define _mm_insert_ps(a, b, n) __builtin_andoc_insn(__m128, "insertps %3, %2, %0", (__m128)(a), (__m128)(b), (n))
#define _MM_MK_INSERTPS_NDX(from, to, zero) (((from) << 6) | ((to) << 4) | (zero))
#define _MM_EXTRACT_FLOAT(to, a, n) ((to) = ((__v4sf)(__m128)(a))[(n) & 3])
#define _MM_PICK_OUT_PS(a, n) _mm_insert_ps(_mm_setzero_ps(), (a), _MM_MK_INSERTPS_NDX((n), 0, 0x0e))

/* SSE4.2: strings. Lengths are in eax and edx, an index comes in ecx, a mask in xmm0. */
#define _SIDD_UBYTE_OPS 0x00
#define _SIDD_UWORD_OPS 0x01
#define _SIDD_SBYTE_OPS 0x02
#define _SIDD_SWORD_OPS 0x03
#define _SIDD_CMP_EQUAL_ANY 0x00
#define _SIDD_CMP_RANGES 0x04
#define _SIDD_CMP_EQUAL_EACH 0x08
#define _SIDD_CMP_EQUAL_ORDERED 0x0c
#define _SIDD_POSITIVE_POLARITY 0x00
#define _SIDD_NEGATIVE_POLARITY 0x10
#define _SIDD_MASKED_POSITIVE_POLARITY 0x20
#define _SIDD_MASKED_NEGATIVE_POLARITY 0x30
#define _SIDD_LEAST_SIGNIFICANT 0x00
#define _SIDD_MOST_SIGNIFICANT 0x40
#define _SIDD_BIT_MASK 0x00
#define _SIDD_UNIT_MASK 0x40
#define __x86_istr(type, insn, out, a, b, n)                                                   \
  __extension__({                                                                              \
    type __r;                                                                                  \
    __asm__(insn " %3, %2, %1" : out(__r) : "x"((__m128i)(a)), "x"((__m128i)(b)), "i"(n) : "cc"); \
    __r;                                                                                       \
  })
#define __x86_estr(type, insn, out, a, la, b, lb, n)                                      \
  __extension__({                                                                         \
    type __r;                                                                             \
    __asm__(insn " %5, %2, %1" : out(__r) : "x"((__m128i)(a)), "x"((__m128i)(b)),         \
            "a"((int)(la)), "d"((int)(lb)), "i"(n) : "cc");                               \
    __r;                                                                                  \
  })
/* The same with a flag as the result. */
#define __x86_istrf(cond, a, b, n)                                                        \
  __extension__({                                                                         \
    int __r;                                                                              \
    __asm__("pcmpistri %3, %2, %1; set" cond " %b0; movzbl %b0, %0" : "=c"(__r)           \
            : "x"((__m128i)(a)), "x"((__m128i)(b)), "i"(n) : "cc");                       \
    __r;                                                                                  \
  })
#define __x86_estrf(cond, a, la, b, lb, n)                                                \
  __extension__({                                                                         \
    int __r;                                                                              \
    __asm__("pcmpestri %5, %2, %1; set" cond " %b0; movzbl %b0, %0" : "=c"(__r)           \
            : "x"((__m128i)(a)), "x"((__m128i)(b)), "a"((int)(la)), "d"((int)(lb)), "i"(n) : "cc"); \
    __r;                                                                                  \
  })
#define _mm_cmpistrm(a, b, n) __x86_istr(__m128i, "pcmpistrm", "=Yz", a, b, n)
#define _mm_cmpistri(a, b, n) __x86_istr(int, "pcmpistri", "=c", a, b, n)
#define _mm_cmpestrm(a, la, b, lb, n) __x86_estr(__m128i, "pcmpestrm", "=Yz", a, la, b, lb, n)
#define _mm_cmpestri(a, la, b, lb, n) __x86_estr(int, "pcmpestri", "=c", a, la, b, lb, n)
#define _mm_cmpistra(a, b, n) __x86_istrf("a", a, b, n)
#define _mm_cmpistrc(a, b, n) __x86_istrf("c", a, b, n)
#define _mm_cmpistro(a, b, n) __x86_istrf("o", a, b, n)
#define _mm_cmpistrs(a, b, n) __x86_istrf("s", a, b, n)
#define _mm_cmpistrz(a, b, n) __x86_istrf("e", a, b, n)
#define _mm_cmpestra(a, la, b, lb, n) __x86_estrf("a", a, la, b, lb, n)
#define _mm_cmpestrc(a, la, b, lb, n) __x86_estrf("c", a, la, b, lb, n)
#define _mm_cmpestro(a, la, b, lb, n) __x86_estrf("o", a, la, b, lb, n)
#define _mm_cmpestrs(a, la, b, lb, n) __x86_estrf("s", a, la, b, lb, n)
#define _mm_cmpestrz(a, la, b, lb, n) __x86_estrf("e", a, la, b, lb, n)

/* SSE4.2: CRC-32C. */
__x86_fn unsigned _mm_crc32_u8(unsigned __c, unsigned char __v) { return __builtin_andoc_insn(unsigned, "crc32b %b2, %0", __c, __v); }
__x86_fn unsigned _mm_crc32_u16(unsigned __c, unsigned short __v) { return __builtin_andoc_insn(unsigned, "crc32w %w2, %0", __c, __v); }
__x86_fn unsigned _mm_crc32_u32(unsigned __c, unsigned __v) { return __builtin_andoc_insn(unsigned, "crc32l %2, %0", __c, __v); }
__x86_fn unsigned long long _mm_crc32_u64(unsigned long long __c, unsigned long long __v) {
  return __builtin_andoc_insn(unsigned long long, "crc32q %2, %0", __c, __v);
}

#endif
