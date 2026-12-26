/* fmaintrin.h - FMA: a * b + c with one rounding. The packed forms add to the
   register of c, which is right for sums in loops; the scalar ones have to keep
   the upper lanes of a.
   Written by tools/gen_x86.py from tools/x86/fmaintrin.h: change that, not this file. */
#ifndef _FMAINTRIN_H_INCLUDED
#define _FMAINTRIN_H_INCLUDED
#include <avxintrin.h>
#pragma andoc table "fmaintrin.tab"
#endif
