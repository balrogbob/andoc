/* complex.h - complex arithmetic (C11 7.3, C23 7.3).
 *
 * Linux and Android: the C library's header, and what an older Bionic lacks.
 * Windows, both flavours: all of it is here. ucrt's own header describes the
 * complex types as structures; the functions are AndoC's (runtime/c23/cplx_*.c). */
#ifndef _ANDOC_COMPLEX_H
#define _ANDOC_COMPLEX_H

#if !defined(__ANDOC_WINDOWS__)
#include_next <complex.h>
#endif

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(__STDC_VERSION_COMPLEX_H__)
#define __STDC_VERSION_COMPLEX_H__ 202311L
#endif

#ifndef complex
#define complex _Complex
#endif
#ifndef _Complex_I
#define _Complex_I (__extension__ 1.0iF)
#endif
#ifndef I
#define I _Complex_I
#endif

/* Bionic writes these as initializers with two values, a clang extension. */
#if defined(__ANDROID__)
#undef CMPLX
#undef CMPLXF
#undef CMPLXL
#endif
#if !defined(CMPLX) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define CMPLX(x, y) (__builtin_complex((double)(x), (double)(y)))
#define CMPLXF(x, y) (__builtin_complex((float)(x), (float)(y)))
#define CMPLXL(x, y) (__builtin_complex((long double)(x), (long double)(y)))
#endif

#if defined(__ANDOC_WINDOWS__) || defined(__ANDROID__)
#ifdef __cplusplus
extern "C" {
#endif
#define __ANDOC_C1(n)                                                           \
  double _Complex (n)(double _Complex); float _Complex (n##f)(float _Complex);  \
  long double _Complex (n##l)(long double _Complex);
#define __ANDOC_CR(n)                                                           \
  double (n)(double _Complex); float (n##f)(float _Complex);                    \
  long double (n##l)(long double _Complex);
/* Bionic declares some of these only from API level 26: clog, cpow, and the
 * long double functions but for cabsl, cargl, cimagl, conjl, cprojl, creall and
 * csqrtl. Below that they come from libandoc_c23. */
__ANDOC_C1(cacos)
__ANDOC_C1(casin)
__ANDOC_C1(catan)
__ANDOC_C1(ccos)
__ANDOC_C1(csin)
__ANDOC_C1(ctan)
__ANDOC_C1(cacosh)
__ANDOC_C1(casinh)
__ANDOC_C1(catanh)
__ANDOC_C1(ccosh)
__ANDOC_C1(csinh)
__ANDOC_C1(ctanh)
__ANDOC_C1(cexp)
__ANDOC_C1(clog)
__ANDOC_C1(csqrt)
__ANDOC_C1(conj)
__ANDOC_C1(cproj)
__ANDOC_CR(cabs)
__ANDOC_CR(carg)
__ANDOC_CR(cimag)
__ANDOC_CR(creal)
double _Complex (cpow)(double _Complex, double _Complex);
float _Complex (cpowf)(float _Complex, float _Complex);
long double _Complex (cpowl)(long double _Complex, long double _Complex);
#ifdef __cplusplus
}
#endif
#endif

#endif
