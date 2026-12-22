/* cplx.h - shared by the <complex.h> functions, cplx_*.c.
 *
 * Bionic has clog, cpow and most of the long double functions only from API
 * level 26; on Windows all of them are these (ucrt has its own, which take
 * structures and which older Wine versions lack).
 *
 * A file cplx_NAME.c defines its functions for all types: it includes
 * cplx_each.h, which includes the file again with T set to double, then to
 * long double where that differs. The float functions compute in double, whose
 * range and precision leave only the last rounding to see.
 *
 * Results for zeros, infinities and NaNs are those of C11 Annex G (with the
 * corrections of C23), signs of zeros and branch cuts included. Where Annex G
 * leaves a sign open, any may come out. */
#ifndef ANDOC_RT_CPLX_H
#define ANDOC_RT_CPLX_H

#include "c23.h"

#define M1(n) C23_EXTERN double n(double); C23_EXTERN long double n##l(long double);
#define M2(n) C23_EXTERN double n(double, double); \
  C23_EXTERN long double n##l(long double, long double);
M1(sqrt) M1(exp) M1(log) M1(log1p) M1(sin) M1(cos) M1(tan) M1(asin) M1(acos) M1(atan)
M1(sinh) M1(cosh) M1(tanh) M2(atan2) M2(hypot) M2(pow) M2(copysign)
#undef M1
#undef M2
C23_EXTERN double fma(double, double, double);
C23_EXTERN long double fmal(long double, long double, long double);

/* The functions one file uses from another. */
double _Complex clog(double _Complex);
double _Complex cexp(double _Complex);
long double _Complex clogl(long double _Complex);
long double _Complex cexpl(long double _Complex);

/* float functions, and long double ones that are the same as double's */
#define CPLX_FLOAT1(n) \
  float _Complex n##f(float _Complex z) { return (float _Complex)n((double _Complex)z); }
#if __LDBL_MANT_DIG__ == 53
#define CPLX_LONG1(n) \
  long double _Complex n##l(long double _Complex z) { \
    return (long double _Complex)n((double _Complex)z); \
  }
#else
#define CPLX_LONG1(n)
#endif

#endif
