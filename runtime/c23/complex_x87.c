/*
 * AndoC runtime: __mulxc3 and __divxc3, the helpers of runtime/complex.c for
 * the x87 long double of Linux on x86_64. They are here because libandoc_rt.a
 * serves Android too, whose long double is another type.
 */
#include <float.h>

#if LDBL_MANT_DIG == 64
typedef union {
    long double v;
    struct { unsigned long long m; unsigned short se; } p;
} cx_xbits;
#define T long double
#define CX_MUL __mulxc3
#define CX_DIV __divxc3
#define CX_BITS cx_xbits
#define CX_EXP(x) ((x).p.se & 32767)
#define CX_SET(x, e) ((x).p.m = 1ULL << 63, (x).p.se = (unsigned short)(e))
#define CX_SIGN(x) ((x).p.se >> 15)
#define CX_BIAS 16383
#define CX_PREC 64
#define CX_SAFE 0x1p8000L
#include "../complex_t.h"
#endif
