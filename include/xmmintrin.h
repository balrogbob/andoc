/* xmmintrin.h - SSE: vectors of four floats.
   Written by tools/gen_x86.py from tools/x86/xmmintrin.h: change that, not this file. */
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
enum _mm_hint { _MM_HINT_NTA = 0, _MM_HINT_T2 = 1, _MM_HINT_T1 = 2, _MM_HINT_T0 = 3, _MM_HINT_ET1 = 6, _MM_HINT_ET0 = 7, _MM_HINT_IT1 = 18, _MM_HINT_IT0 = 19 };
#pragma andoc table "xmmintrin.tab"
#endif
