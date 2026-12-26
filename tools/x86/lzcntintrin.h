/* lzcntintrin.h - LZCNT: leading zeros, the width for 0. */
#ifndef _LZCNTINTRIN_H_INCLUDED
#define _LZCNTINTRIN_H_INCLUDED
#include <andoc_x86.h>

__x86_fn unsigned __lzcnt32(unsigned __a) { return __builtin_andoc_insn(unsigned, "lzcntl %1, %0", __a); }
__x86_fn unsigned long long __lzcnt64(unsigned long long __a) { return __builtin_andoc_insn(unsigned long long, "lzcntq %1, %0", __a); }
__x86_fn unsigned short __lzcnt16(unsigned short __a) { return (unsigned short)(__lzcnt32(__a) - 16); }
#define _lzcnt_u32 __lzcnt32
#define _lzcnt_u64 __lzcnt64

#endif
