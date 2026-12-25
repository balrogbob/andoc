/* popcntintrin.h - counting bits. */
#ifndef _POPCNTINTRIN_H_INCLUDED
#define _POPCNTINTRIN_H_INCLUDED
#include <andoc_x86.h>

__x86_fn int _mm_popcnt_u32(unsigned __a) { return __builtin_andoc_insn(int, "popcntl %1, %0", __a); }
__x86_fn long long _mm_popcnt_u64(unsigned long long __a) { return __builtin_andoc_insn(long long, "popcntq %1, %0", __a); }

#endif
