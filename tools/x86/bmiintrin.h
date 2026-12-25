/* bmiintrin.h - BMI1. What C can say needs no instruction of its own. */
#ifndef _BMIINTRIN_H_INCLUDED
#define _BMIINTRIN_H_INCLUDED
#include <andoc_x86.h>

__x86_fn unsigned __andn_u32(unsigned __a, unsigned __b) { return ~__a & __b; }
__x86_fn unsigned __blsi_u32(unsigned __a) { return __a & -__a; }
__x86_fn unsigned __blsmsk_u32(unsigned __a) { return __a ^ (__a - 1); }
__x86_fn unsigned __blsr_u32(unsigned __a) { return __a & (__a - 1); }
__x86_fn unsigned long long __andn_u64(unsigned long long __a, unsigned long long __b) { return ~__a & __b; }
__x86_fn unsigned long long __blsi_u64(unsigned long long __a) { return __a & -__a; }
__x86_fn unsigned long long __blsmsk_u64(unsigned long long __a) { return __a ^ (__a - 1); }
__x86_fn unsigned long long __blsr_u64(unsigned long long __a) { return __a & (__a - 1); }
/* The control word has the start in bits 0 to 7 and the length in bits 8 to 15. */
__x86_fn unsigned __bextr_u32(unsigned __a, unsigned __c) { return __builtin_andoc_insn(unsigned, "bextrl %2, %1, %0", __a, __c); }
__x86_fn unsigned long long __bextr_u64(unsigned long long __a, unsigned long long __c) { return __builtin_andoc_insn(unsigned long long, "bextrq %2, %1, %0", __a, __c); }
__x86_fn unsigned _bextr_u32(unsigned __a, unsigned __s, unsigned __n) { return __bextr_u32(__a, (__s & 255) | (__n & 255) << 8); }
__x86_fn unsigned long long _bextr_u64(unsigned long long __a, unsigned __s, unsigned __n) { return __bextr_u64(__a, (__s & 255) | (__n & 255) << 8); }
/* Trailing zeros, the width for 0. */
__x86_fn unsigned __tzcnt_u32(unsigned __a) { return __builtin_andoc_insn(unsigned, "tzcntl %1, %0", __a); }
__x86_fn unsigned long long __tzcnt_u64(unsigned long long __a) { return __builtin_andoc_insn(unsigned long long, "tzcntq %1, %0", __a); }
__x86_fn unsigned short __tzcnt_u16(unsigned short __a) { return (unsigned short)__tzcnt_u32(__a | 0x10000u); }
#define _andn_u32 __andn_u32
#define _andn_u64 __andn_u64
#define _blsi_u32 __blsi_u32
#define _blsi_u64 __blsi_u64
#define _blsmsk_u32 __blsmsk_u32
#define _blsmsk_u64 __blsmsk_u64
#define _blsr_u32 __blsr_u32
#define _blsr_u64 __blsr_u64
#define _tzcnt_u16 __tzcnt_u16
#define _tzcnt_u32 __tzcnt_u32
#define _tzcnt_u64 __tzcnt_u64

#endif
