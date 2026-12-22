/*
 * AndoC runtime: __mulsc3, __divsc3, __muldc3 and __divdc3, which code for
 * complex multiplication (when both parts come out as NaN) and division
 * calls, and __multc3 and __divtc3 where long double is binary128. The x87
 * versions are in runtime/c23/complex_x87.c.
 */
#include <float.h>

typedef unsigned long long cx_u64;

#define CX_JOIN2(a, b) a##b
#define CX_JOIN(a, b) CX_JOIN2(a, b)
/* The helpers of complex_t.h get a suffix, to have one set for each type. */
#define cx_finite CX_JOIN(cx_finite_, CX_TAG)
#define cx_nan CX_JOIN(cx_nan_, CX_TAG)
#define cx_inf CX_JOIN(cx_inf_, CX_TAG)
#define cx_abs CX_JOIN(cx_abs_, CX_TAG)
#define cx_inf_value CX_JOIN(cx_inf_value_, CX_TAG)
#define cx_box CX_JOIN(cx_box_, CX_TAG)
#define cx_exponent CX_JOIN(cx_exponent_, CX_TAG)
#define cx_scale CX_JOIN(cx_scale_, CX_TAG)

typedef union { float v; unsigned u; } cx_fbits;
#define CX_TAG f
#define T float
#define CX_MUL __mulsc3
#define CX_DIV __divsc3
#define CX_BITS cx_fbits
#define CX_EXP(x) ((x).u >> 23 & 255)
#define CX_SET(x, e) ((x).u = (unsigned)(e) << 23)
#define CX_SIGN(x) ((x).u >> 31)
#define CX_BIAS 127
#define CX_PREC 24
#define CX_WIDE double
#include "complex_t.h"
#undef CX_TAG
#undef T
#undef CX_MUL
#undef CX_DIV
#undef CX_BITS
#undef CX_EXP
#undef CX_SET
#undef CX_SIGN
#undef CX_BIAS
#undef CX_PREC
#undef CX_WIDE

typedef union { double v; cx_u64 u; } cx_dbits;
#define CX_TAG d
#define T double
#define CX_MUL __muldc3
#define CX_DIV __divdc3
#define CX_BITS cx_dbits
#define CX_EXP(x) ((x).u >> 52 & 2047)
#define CX_SET(x, e) ((x).u = (cx_u64)(e) << 52)
#define CX_SIGN(x) ((x).u >> 63)
#define CX_BIAS 1023
#define CX_PREC 53
#define CX_SAFE 0x1p480
#include "complex_t.h"

#if LDBL_MANT_DIG == 113
#undef CX_TAG
#undef T
#undef CX_MUL
#undef CX_DIV
#undef CX_BITS
#undef CX_EXP
#undef CX_SET
#undef CX_SIGN
#undef CX_BIAS
#undef CX_PREC
#undef CX_SAFE

typedef union { long double v; cx_u64 u[2]; } cx_tbits;
#define CX_TAG t
#define T long double
#define CX_MUL __multc3
#define CX_DIV __divtc3
#define CX_BITS cx_tbits
#define CX_EXP(x) ((x).u[1] >> 48 & 32767)
#define CX_SET(x, e) ((x).u[0] = 0, (x).u[1] = (cx_u64)(e) << 48)
#define CX_SIGN(x) ((x).u[1] >> 63)
#define CX_BIAS 16383
#define CX_PREC 113
#define CX_SAFE 0x1p8000L
#include "complex_t.h"
#endif
