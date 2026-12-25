/* mmintrin.h - vectors of 64 bits. The functions work in xmm registers, so the
   x87 registers are left alone and _mm_empty() is needed only after MMX
   instructions in asm statements. */
#ifndef _MMINTRIN_H_INCLUDED
#define _MMINTRIN_H_INCLUDED
#include <andoc_x86.h>

typedef int __m64 __attribute__((__vector_size__(8), __may_alias__));
typedef int __m64_u __attribute__((__vector_size__(8), __may_alias__, __aligned__(1)));
typedef char __v8qi __attribute__((__vector_size__(8)));
typedef signed char __v8qs __attribute__((__vector_size__(8)));
typedef unsigned char __v8qu __attribute__((__vector_size__(8)));
typedef short __v4hi __attribute__((__vector_size__(8)));
typedef unsigned short __v4hu __attribute__((__vector_size__(8)));
typedef int __v2si __attribute__((__vector_size__(8)));
typedef unsigned __v2su __attribute__((__vector_size__(8)));
typedef float __v2sf __attribute__((__vector_size__(8)));
typedef long long __v1di __attribute__((__vector_size__(8)));
typedef unsigned long long __v1du __attribute__((__vector_size__(8)));

__x86_fn void _mm_empty(void) { __asm__ __volatile__("emms"); }

__x86_fn __m64 _mm_cvtsi32_si64(int __a) { return (__m64){__a, 0}; }
__x86_fn int _mm_cvtsi64_si32(__m64 __a) { return __a[0]; }
__x86_fn __m64 _mm_cvtsi64_m64(long long __a) { return (__m64)__a; }
__x86_fn long long _mm_cvtm64_si64(__m64 __a) { return (long long)__a; }
#define _mm_cvtsi64x_si64 _mm_cvtsi64_m64
#define _mm_set_pi64x _mm_cvtsi64_m64
#define _mm_cvtsi64_si64x _mm_cvtm64_si64

__x86_fn __m64 _mm_setzero_si64(void) { return (__m64){0, 0}; }
__x86_fn __m64 _mm_set_pi32(int __b, int __a) { return (__m64){__a, __b}; }
__x86_fn __m64 _mm_set_pi16(short __d, short __c, short __b, short __a) { return (__m64)(__v4hi){__a, __b, __c, __d}; }
__x86_fn __m64 _mm_set_pi8(char __h, char __g, char __f, char __e, char __d, char __c, char __b, char __a) {
  return (__m64)(__v8qi){__a, __b, __c, __d, __e, __f, __g, __h};
}
__x86_fn __m64 _mm_setr_pi32(int __a, int __b) { return (__m64){__a, __b}; }
__x86_fn __m64 _mm_setr_pi16(short __a, short __b, short __c, short __d) { return (__m64)(__v4hi){__a, __b, __c, __d}; }
__x86_fn __m64 _mm_setr_pi8(char __a, char __b, char __c, char __d, char __e, char __f, char __g, char __h) {
  return (__m64)(__v8qi){__a, __b, __c, __d, __e, __f, __g, __h};
}
__x86_fn __m64 _mm_set1_pi32(int __a) { return (__m64){__a, __a}; }
__x86_fn __m64 _mm_set1_pi16(short __a) { return (__m64)(__v4hi){__a, __a, __a, __a}; }
__x86_fn __m64 _mm_set1_pi8(char __a) { return (__m64)(__v8qi){__a, __a, __a, __a, __a, __a, __a, __a}; }

/* Instructions that mix the halves of a register get both operands in one. */
__x86_fn __m64 _mm_packs_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; packsswb %0, %0", __a, __b); }
__x86_fn __m64 _mm_packs_pi32(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; packssdw %0, %0", __a, __b); }
__x86_fn __m64 _mm_packs_pu16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklqdq %2, %0; packuswb %0, %0", __a, __b); }
__x86_fn __m64 _mm_unpackhi_pi8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklbw %2, %0; psrldq $8, %0", __a, __b); }
__x86_fn __m64 _mm_unpackhi_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklwd %2, %0; psrldq $8, %0", __a, __b); }
__x86_fn __m64 _mm_unpackhi_pi32(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpckldq %2, %0; psrldq $8, %0", __a, __b); }
__x86_fn __m64 _mm_unpacklo_pi8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklbw %2, %0", __a, __b); }
__x86_fn __m64 _mm_unpacklo_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpcklwd %2, %0", __a, __b); }
__x86_fn __m64 _mm_unpacklo_pi32(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "punpckldq %2, %0", __a, __b); }

__x86_fn __m64 _mm_add_pi8(__m64 __a, __m64 __b) { return (__m64)((__v8qu)__a + (__v8qu)__b); }
__x86_fn __m64 _mm_add_pi16(__m64 __a, __m64 __b) { return (__m64)((__v4hu)__a + (__v4hu)__b); }
__x86_fn __m64 _mm_add_pi32(__m64 __a, __m64 __b) { return (__m64)((__v2su)__a + (__v2su)__b); }
__x86_fn __m64 _mm_add_si64(__m64 __a, __m64 __b) { return (__m64)((__v1du)__a + (__v1du)__b); }
__x86_fn __m64 _mm_sub_pi8(__m64 __a, __m64 __b) { return (__m64)((__v8qu)__a - (__v8qu)__b); }
__x86_fn __m64 _mm_sub_pi16(__m64 __a, __m64 __b) { return (__m64)((__v4hu)__a - (__v4hu)__b); }
__x86_fn __m64 _mm_sub_pi32(__m64 __a, __m64 __b) { return (__m64)((__v2su)__a - (__v2su)__b); }
__x86_fn __m64 _mm_sub_si64(__m64 __a, __m64 __b) { return (__m64)((__v1du)__a - (__v1du)__b); }
__x86_fn __m64 _mm_adds_pi8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "paddsb %2, %0", __a, __b); }
__x86_fn __m64 _mm_adds_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "paddsw %2, %0", __a, __b); }
__x86_fn __m64 _mm_adds_pu8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "paddusb %2, %0", __a, __b); }
__x86_fn __m64 _mm_adds_pu16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "paddusw %2, %0", __a, __b); }
__x86_fn __m64 _mm_subs_pi8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "psubsb %2, %0", __a, __b); }
__x86_fn __m64 _mm_subs_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "psubsw %2, %0", __a, __b); }
__x86_fn __m64 _mm_subs_pu8(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "psubusb %2, %0", __a, __b); }
__x86_fn __m64 _mm_subs_pu16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "psubusw %2, %0", __a, __b); }
__x86_fn __m64 _mm_madd_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pmaddwd %2, %0", __a, __b); }
__x86_fn __m64 _mm_mulhi_pi16(__m64 __a, __m64 __b) { return __builtin_andoc_insn(__m64, "pmulhw %2, %0", __a, __b); }
__x86_fn __m64 _mm_mullo_pi16(__m64 __a, __m64 __b) { return (__m64)((__v4hu)__a * (__v4hu)__b); }

__x86_fn __m64 _mm_sll_pi16(__m64 __a, __m64 __n) { return __builtin_andoc_insn(__m64, "psllw %2, %0", __a, __n); }
__x86_fn __m64 _mm_sll_pi32(__m64 __a, __m64 __n) { return __builtin_andoc_insn(__m64, "pslld %2, %0", __a, __n); }
__x86_fn __m64 _mm_sll_si64(__m64 __a, __m64 __n) { return __builtin_andoc_insn(__m64, "psllq %2, %0", __a, __n); }
__x86_fn __m64 _mm_srl_pi16(__m64 __a, __m64 __n) { return __builtin_andoc_insn(__m64, "psrlw %2, %0", __a, __n); }
__x86_fn __m64 _mm_srl_pi32(__m64 __a, __m64 __n) { return __builtin_andoc_insn(__m64, "psrld %2, %0", __a, __n); }
__x86_fn __m64 _mm_srl_si64(__m64 __a, __m64 __n) { return __builtin_andoc_insn(__m64, "psrlq %2, %0", __a, __n); }
__x86_fn __m64 _mm_sra_pi16(__m64 __a, __m64 __n) { return __builtin_andoc_insn(__m64, "psraw %2, %0", __a, __n); }
__x86_fn __m64 _mm_sra_pi32(__m64 __a, __m64 __n) { return __builtin_andoc_insn(__m64, "psrad %2, %0", __a, __n); }
__x86_fn __m64 _mm_slli_pi16(__m64 __a, int __n) { return (unsigned)__n > 15 ? (__m64){0, 0} : (__m64)((__v4hu)__a << __n); }
__x86_fn __m64 _mm_slli_pi32(__m64 __a, int __n) { return (unsigned)__n > 31 ? (__m64){0, 0} : (__m64)((__v2su)__a << __n); }
__x86_fn __m64 _mm_slli_si64(__m64 __a, int __n) { return (unsigned)__n > 63 ? (__m64){0, 0} : (__m64)((__v1du)__a << __n); }
__x86_fn __m64 _mm_srli_pi16(__m64 __a, int __n) { return (unsigned)__n > 15 ? (__m64){0, 0} : (__m64)((__v4hu)__a >> __n); }
__x86_fn __m64 _mm_srli_pi32(__m64 __a, int __n) { return (unsigned)__n > 31 ? (__m64){0, 0} : (__m64)((__v2su)__a >> __n); }
__x86_fn __m64 _mm_srli_si64(__m64 __a, int __n) { return (unsigned)__n > 63 ? (__m64){0, 0} : (__m64)((__v1du)__a >> __n); }
__x86_fn __m64 _mm_srai_pi16(__m64 __a, int __n) { return (__m64)((__v4hi)__a >> ((unsigned)__n > 15 ? 15 : __n)); }
__x86_fn __m64 _mm_srai_pi32(__m64 __a, int __n) { return (__m64)((__v2si)__a >> ((unsigned)__n > 31 ? 31 : __n)); }

__x86_fn __m64 _mm_and_si64(__m64 __a, __m64 __b) { return __a & __b; }
__x86_fn __m64 _mm_andnot_si64(__m64 __a, __m64 __b) { return ~__a & __b; }
__x86_fn __m64 _mm_or_si64(__m64 __a, __m64 __b) { return __a | __b; }
__x86_fn __m64 _mm_xor_si64(__m64 __a, __m64 __b) { return __a ^ __b; }
__x86_fn __m64 _mm_cmpeq_pi8(__m64 __a, __m64 __b) { return (__m64)((__v8qs)__a == (__v8qs)__b); }
__x86_fn __m64 _mm_cmpeq_pi16(__m64 __a, __m64 __b) { return (__m64)((__v4hi)__a == (__v4hi)__b); }
__x86_fn __m64 _mm_cmpeq_pi32(__m64 __a, __m64 __b) { return (__m64)((__v2si)__a == (__v2si)__b); }
__x86_fn __m64 _mm_cmpgt_pi8(__m64 __a, __m64 __b) { return (__m64)((__v8qs)__a > (__v8qs)__b); }
__x86_fn __m64 _mm_cmpgt_pi16(__m64 __a, __m64 __b) { return (__m64)((__v4hi)__a > (__v4hi)__b); }
__x86_fn __m64 _mm_cmpgt_pi32(__m64 __a, __m64 __b) { return (__m64)((__v2si)__a > (__v2si)__b); }

/* The older names. */
#define _m_empty _mm_empty
#define _m_from_int _mm_cvtsi32_si64
#define _m_from_int64 _mm_cvtsi64_m64
#define _m_to_int _mm_cvtsi64_si32
#define _m_to_int64 _mm_cvtm64_si64
#define _m_packsswb _mm_packs_pi16
#define _m_packssdw _mm_packs_pi32
#define _m_packuswb _mm_packs_pu16
#define _m_punpckhbw _mm_unpackhi_pi8
#define _m_punpckhwd _mm_unpackhi_pi16
#define _m_punpckhdq _mm_unpackhi_pi32
#define _m_punpcklbw _mm_unpacklo_pi8
#define _m_punpcklwd _mm_unpacklo_pi16
#define _m_punpckldq _mm_unpacklo_pi32
#define _m_paddb _mm_add_pi8
#define _m_paddw _mm_add_pi16
#define _m_paddd _mm_add_pi32
#define _m_paddsb _mm_adds_pi8
#define _m_paddsw _mm_adds_pi16
#define _m_paddusb _mm_adds_pu8
#define _m_paddusw _mm_adds_pu16
#define _m_psubb _mm_sub_pi8
#define _m_psubw _mm_sub_pi16
#define _m_psubd _mm_sub_pi32
#define _m_psubsb _mm_subs_pi8
#define _m_psubsw _mm_subs_pi16
#define _m_psubusb _mm_subs_pu8
#define _m_psubusw _mm_subs_pu16
#define _m_pmaddwd _mm_madd_pi16
#define _m_pmulhw _mm_mulhi_pi16
#define _m_pmullw _mm_mullo_pi16
#define _m_psllw _mm_sll_pi16
#define _m_psllwi _mm_slli_pi16
#define _m_pslld _mm_sll_pi32
#define _m_pslldi _mm_slli_pi32
#define _m_psllq _mm_sll_si64
#define _m_psllqi _mm_slli_si64
#define _m_psraw _mm_sra_pi16
#define _m_psrawi _mm_srai_pi16
#define _m_psrad _mm_sra_pi32
#define _m_psradi _mm_srai_pi32
#define _m_psrlw _mm_srl_pi16
#define _m_psrlwi _mm_srli_pi16
#define _m_psrld _mm_srl_pi32
#define _m_psrldi _mm_srli_pi32
#define _m_psrlq _mm_srl_si64
#define _m_psrlqi _mm_srli_si64
#define _m_pand _mm_and_si64
#define _m_pandn _mm_andnot_si64
#define _m_por _mm_or_si64
#define _m_pxor _mm_xor_si64
#define _m_pcmpeqb _mm_cmpeq_pi8
#define _m_pcmpeqw _mm_cmpeq_pi16
#define _m_pcmpeqd _mm_cmpeq_pi32
#define _m_pcmpgtb _mm_cmpgt_pi8
#define _m_pcmpgtw _mm_cmpgt_pi16
#define _m_pcmpgtd _mm_cmpgt_pi32

#endif
