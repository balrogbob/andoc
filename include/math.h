/* math.h - the C library's header and what C23 adds to it. */
#include_next <math.h>

#if defined(__GLIBC__) && !defined(__ANDOC_POSIX__)    /* its macro takes __builtin_signbitf for a function */
#undef signbit
#define signbit(x) (__builtin_signbit(x))
#endif

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_MATH_H)
#define _ANDOC_C23_MATH_H
#ifndef __STDC_VERSION_MATH_H__
#define __STDC_VERSION_MATH_H__ 202311L
#endif

/* In libandoc_c23 when the C library has none (runtime/c23/math_*.c). The names
 * are in parentheses because a C library may have macros for them. */
#define __ANDOC_F1(n) double (n)(double); float (n##f)(float); long double (n##l)(long double);
#define __ANDOC_F2(n)                                                           \
  double (n)(double, double); float (n##f)(float, float);                       \
  long double (n##l)(long double, long double);
#define __ANDOC_FN(n)                                                           \
  double (n)(double, long long); float (n##f)(float, long long);                \
  long double (n##l)(long double, long long);
#define __ANDOC_FROMFP(n)                                                       \
  double (n)(double, int, unsigned); float (n##f)(float, int, unsigned);        \
  long double (n##l)(long double, int, unsigned);
__ANDOC_F1(acospi)
__ANDOC_F1(asinpi)
__ANDOC_F1(atanpi)
__ANDOC_F1(cospi)
__ANDOC_F1(sinpi)
__ANDOC_F1(tanpi)
__ANDOC_F1(exp10)
__ANDOC_F1(exp10m1)
__ANDOC_F1(exp2m1)
__ANDOC_F1(log10p1)
__ANDOC_F1(log2p1)
__ANDOC_F1(logp1)
__ANDOC_F1(rsqrt)
__ANDOC_F1(roundeven)
__ANDOC_F1(nextup)
__ANDOC_F1(nextdown)
__ANDOC_F2(atan2pi)
__ANDOC_F2(powr)
__ANDOC_F2(fmaximum)
__ANDOC_F2(fminimum)
__ANDOC_F2(fmaximum_mag)
__ANDOC_F2(fminimum_mag)
__ANDOC_F2(fmaximum_num)
__ANDOC_F2(fminimum_num)
__ANDOC_F2(fmaximum_mag_num)
__ANDOC_F2(fminimum_mag_num)
__ANDOC_FN(compoundn)
__ANDOC_FN(pown)
__ANDOC_FN(rootn)
long (llogb)(double);
long (llogbf)(float);
long (llogbl)(long double);

/* Results of a narrower type, rounded once. */
float (fadd)(double, double);
float (faddl)(long double, long double);
double (daddl)(long double, long double);
float (fsub)(double, double);
float (fsubl)(long double, long double);
double (dsubl)(long double, long double);
float (fmul)(double, double);
float (fmull)(long double, long double);
double (dmull)(long double, long double);
float (fdiv)(double, double);
float (fdivl)(long double, long double);
double (ddivl)(long double, long double);
float (fsqrt)(double);
float (fsqrtl)(long double);
double (dsqrtl)(long double);
float (ffma)(double, double, double);
float (ffmal)(long double, long double, long double);
double (dfmal)(long double, long double, long double);

/* glibc has had fromfp and its variants with the integer result of an earlier
 * specification. */
#if defined(__GLIBC__) && !defined(__ANDOC_POSIX__)
#undef fromfp
#define fromfp __andoc_c23_fromfp
#undef fromfpf
#define fromfpf __andoc_c23_fromfpf
#undef fromfpl
#define fromfpl __andoc_c23_fromfpl
#undef fromfpx
#define fromfpx __andoc_c23_fromfpx
#undef fromfpxf
#define fromfpxf __andoc_c23_fromfpxf
#undef fromfpxl
#define fromfpxl __andoc_c23_fromfpxl
#undef ufromfp
#define ufromfp __andoc_c23_ufromfp
#undef ufromfpf
#define ufromfpf __andoc_c23_ufromfpf
#undef ufromfpl
#define ufromfpl __andoc_c23_ufromfpl
#undef ufromfpx
#define ufromfpx __andoc_c23_ufromfpx
#undef ufromfpxf
#define ufromfpxf __andoc_c23_ufromfpxf
#undef ufromfpxl
#define ufromfpxl __andoc_c23_ufromfpxl
__ANDOC_FROMFP(__andoc_c23_fromfp)
__ANDOC_FROMFP(__andoc_c23_fromfpx)
__ANDOC_FROMFP(__andoc_c23_ufromfp)
__ANDOC_FROMFP(__andoc_c23_ufromfpx)
#else
__ANDOC_FROMFP(fromfp)
__ANDOC_FROMFP(fromfpx)
__ANDOC_FROMFP(ufromfp)
__ANDOC_FROMFP(ufromfpx)
#endif
#ifndef FP_INT_UPWARD
#define FP_INT_UPWARD 0
#define FP_INT_DOWNWARD 1
#define FP_INT_TOWARDZERO 2
#define FP_INT_TONEARESTFROMZERO 3
#define FP_INT_TONEAREST 4
#endif
#ifndef FP_LLOGB0
#if defined(__ANDROID__)
#define FP_LLOGB0 (-__LONG_MAX__)
#define FP_LLOGBNAN __LONG_MAX__
#else
#define FP_LLOGB0 (-__LONG_MAX__ - 1)
#define FP_LLOGBNAN __ANDOC_LLOGBNAN
#endif
#endif
#if defined(__ANDOC_WINDOWS__)
#define __ANDOC_LLOGBNAN __LONG_MAX__
#else
#define __ANDOC_LLOGBNAN (-__LONG_MAX__ - 1)
#endif

/* Representations. */
int (canonicalize)(double *, const double *);
double (getpayload)(const double *);
int (setpayload)(double *, double);
int (setpayloadsig)(double *, double);
int (totalorder)(const double *, const double *);
int (totalordermag)(const double *, const double *);
int (canonicalizef)(float *, const float *);
float (getpayloadf)(const float *);
int (setpayloadf)(float *, float);
int (setpayloadsigf)(float *, float);
int (totalorderf)(const float *, const float *);
int (totalordermagf)(const float *, const float *);
int (canonicalizel)(long double *, const long double *);
long double (getpayloadl)(const long double *);
int (setpayloadl)(long double *, long double);
int (setpayloadsigl)(long double *, long double);
int (totalorderl)(const long double *, const long double *);
int (totalordermagl)(const long double *, const long double *);

/* Classification. */
int __andoc_issignaling(double);
int __andoc_issignalingf(float);
int __andoc_issignalingl(long double);
int __andoc_iseqsig(double, double);
int __andoc_iseqsigl(long double, long double);
#ifndef iszero
#define iszero(x) ((x) == 0)
#endif
#ifndef issubnormal
#define issubnormal(x) (fpclassify(x) == FP_SUBNORMAL)
#endif
#ifndef issignaling
#define issignaling(x)                                                          \
  _Generic((x), float: __andoc_issignalingf, long double: __andoc_issignalingl, \
           default: __andoc_issignaling)(x)
#endif
#ifndef iscanonical    /* every encoding of these formats is */
#define iscanonical(x) ((void)(x), 1)
#endif
#ifndef iseqsig
#define iseqsig(x, y)                                                           \
  _Generic((x) + (y), long double: __andoc_iseqsigl, default: __andoc_iseqsig)(x, y)
#endif

#endif
