/* immintrin.h - the instructions of Intel's processors that andoc has functions
   for: SSE to AVX2, FMA, F16C, AES, PCLMUL, SHA and those on general registers.
   Written by tools/gen_x86.py from tools/x86/immintrin.h: change that, not this file. */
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
#pragma andoc table "immintrin.tab"
#endif
