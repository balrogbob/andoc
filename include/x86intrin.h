/* x86intrin.h - all functions for x86 instructions. */
#ifndef _X86INTRIN_H_INCLUDED
#define _X86INTRIN_H_INCLUDED
#include <immintrin.h>

__x86_fn void _m_prefetchw(void *__p) { __builtin_prefetch(__p, 1, 3); }

#endif
