/* immintrin.h - the instructions of Intel's processors that andoc has functions
   for: SSE to AVX2, FMA, F16C, AES, PCLMUL, SHA and those on general registers. */
#ifndef _IMMINTRIN_H_INCLUDED
#define _IMMINTRIN_H_INCLUDED
#include <x86gprintrin.h>
#include <smmintrin.h>
#include <wmmintrin.h>
#include <shaintrin.h>
#include <avxintrin.h>
#include <avx2intrin.h>
#include <fmaintrin.h>
#include <f16cintrin.h>

/* Numbers in memory with the bytes in the other order. */
__x86_fn short _loadbe_i16(const void *__p) { return (short)__builtin_bswap16(*(const __x86_hi *)__p); }
__x86_fn int _loadbe_i32(const void *__p) { return (int)__builtin_bswap32(*(const __x86_si *)__p); }
__x86_fn long long _loadbe_i64(const void *__p) { return (long long)__builtin_bswap64(*(const __x86_di *)__p); }
__x86_fn void _storebe_i16(void *__p, short __a) { *(__x86_hi *)__p = (short)__builtin_bswap16(__a); }
__x86_fn void _storebe_i32(void *__p, int __a) { *(__x86_si *)__p = (int)__builtin_bswap32(__a); }
__x86_fn void _storebe_i64(void *__p, long long __a) { *(__x86_di *)__p = (long long)__builtin_bswap64(__a); }

__x86_fn void _mm_clflushopt(const void *__p) { __asm__ __volatile__("clflushopt %0" : : "m"(*(const char *)__p) : "memory"); }
__x86_fn void _mm_clwb(const void *__p) { __asm__ __volatile__("clwb %0" : : "m"(*(const char *)__p) : "memory"); }

#endif
