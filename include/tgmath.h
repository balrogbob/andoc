/* tgmath.h - type-generic math macros (C11 7.25, C23 7.27).
 *
 * A generic argument of an integer type counts as double; if one is complex, the
 * complex function is meant, and where there is none the call is an error. The
 * functions are chosen with _Generic, so an argument appears more than once in
 * the expansion but is evaluated once. */
#ifndef _ANDOC_TGMATH_H
#define _ANDOC_TGMATH_H

#include <complex.h>
#include <math.h>

/* Called for a complex argument of a function that has only real ones. */
struct __andoc_no_complex_function { int unused; };
extern struct __andoc_no_complex_function __andoc_no_complex_function;

/* A value of the type that x counts as. */
#define __ANDOC_TG(x)                                                           \
  _Generic((x), float: 0.0f, long double: 0.0L, float _Complex: (float _Complex)0, \
           double _Complex: (double _Complex)0,                                 \
           long double _Complex: (long double _Complex)0, default: 0.0)
#define __ANDOC_TG_NOT_COMPLEX                                                  \
  float _Complex: __andoc_no_complex_function,                                  \
  double _Complex: __andoc_no_complex_function,                                 \
  long double _Complex: __andoc_no_complex_function
#define __ANDOC_TG_CALL(fn, type)                                               \
  _Generic((type), float: fn##f, long double: fn##l, __ANDOC_TG_NOT_COMPLEX, default: fn)
/* cfn is the function for complex arguments. */
#define __ANDOC_TGC_CALL(fn, cfn, type)                                         \
  _Generic((type), float: fn##f, long double: fn##l, float _Complex: cfn##f,    \
           double _Complex: cfn, long double _Complex: cfn##l, default: fn)

#define __ANDOC_TG1(f, x) __ANDOC_TG_CALL(f, x)(x)
#define __ANDOC_TG2(f, x, y) __ANDOC_TG_CALL(f, __ANDOC_TG(x) + __ANDOC_TG(y))(x, y)
#define __ANDOC_TG3(f, x, y, z) \
  __ANDOC_TG_CALL(f, __ANDOC_TG(x) + __ANDOC_TG(y) + __ANDOC_TG(z))(x, y, z)
#define __ANDOC_TGC1(f, cf, x) __ANDOC_TGC_CALL(f, cf, x)(x)
/* A real argument here is converted to complex. */
#define __ANDOC_TGZ1(cf, x)                                                     \
  _Generic((x), float: cf##f, float _Complex: cf##f, long double: cf##l,        \
           long double _Complex: cf##l, default: cf)(x)

#undef carg
#define carg(x) __ANDOC_TGZ1(carg, x)
#undef cimag
#define cimag(x) __ANDOC_TGZ1(cimag, x)
#undef conj
#define conj(x) __ANDOC_TGZ1(conj, x)
#undef cproj
#define cproj(x) __ANDOC_TGZ1(cproj, x)
#undef creal
#define creal(x) __ANDOC_TGZ1(creal, x)
#undef acosh
#define acosh(x) __ANDOC_TGC1(acosh, cacosh, x)
#undef asinh
#define asinh(x) __ANDOC_TGC1(asinh, casinh, x)
#undef atanh
#define atanh(x) __ANDOC_TGC1(atanh, catanh, x)
#undef acos
#define acos(x) __ANDOC_TGC1(acos, cacos, x)
#undef asin
#define asin(x) __ANDOC_TGC1(asin, casin, x)
#undef atan
#define atan(x) __ANDOC_TGC1(atan, catan, x)
#undef cos
#define cos(x) __ANDOC_TGC1(cos, ccos, x)
#undef sin
#define sin(x) __ANDOC_TGC1(sin, csin, x)
#undef tan
#define tan(x) __ANDOC_TGC1(tan, ctan, x)
#undef cosh
#define cosh(x) __ANDOC_TGC1(cosh, ccosh, x)
#undef sinh
#define sinh(x) __ANDOC_TGC1(sinh, csinh, x)
#undef tanh
#define tanh(x) __ANDOC_TGC1(tanh, ctanh, x)
#undef exp
#define exp(x) __ANDOC_TGC1(exp, cexp, x)
#undef log
#define log(x) __ANDOC_TGC1(log, clog, x)
#undef sqrt
#define sqrt(x) __ANDOC_TGC1(sqrt, csqrt, x)
#undef fabs
#define fabs(x) __ANDOC_TGC1(fabs, cabs, x)
#undef cbrt
#define cbrt(x) __ANDOC_TG1(cbrt, x)
#undef ceil
#define ceil(x) __ANDOC_TG1(ceil, x)
#undef erf
#define erf(x) __ANDOC_TG1(erf, x)
#undef erfc
#define erfc(x) __ANDOC_TG1(erfc, x)
#undef exp2
#define exp2(x) __ANDOC_TG1(exp2, x)
#undef expm1
#define expm1(x) __ANDOC_TG1(expm1, x)
#undef floor
#define floor(x) __ANDOC_TG1(floor, x)
#undef ilogb
#define ilogb(x) __ANDOC_TG1(ilogb, x)
#undef lgamma
#define lgamma(x) __ANDOC_TG1(lgamma, x)
#undef llrint
#define llrint(x) __ANDOC_TG1(llrint, x)
#undef llround
#define llround(x) __ANDOC_TG1(llround, x)
#undef log10
#define log10(x) __ANDOC_TG1(log10, x)
#undef log1p
#define log1p(x) __ANDOC_TG1(log1p, x)
#undef log2
#define log2(x) __ANDOC_TG1(log2, x)
#undef logb
#define logb(x) __ANDOC_TG1(logb, x)
#undef lrint
#define lrint(x) __ANDOC_TG1(lrint, x)
#undef lround
#define lround(x) __ANDOC_TG1(lround, x)
#undef nearbyint
#define nearbyint(x) __ANDOC_TG1(nearbyint, x)
#undef rint
#define rint(x) __ANDOC_TG1(rint, x)
#undef round
#define round(x) __ANDOC_TG1(round, x)
#undef tgamma
#define tgamma(x) __ANDOC_TG1(tgamma, x)
#undef trunc
#define trunc(x) __ANDOC_TG1(trunc, x)
#undef pow
#define pow(x, y) \
  __ANDOC_TGC_CALL(pow, cpow, __ANDOC_TG(x) + __ANDOC_TG(y))(x, y)
#undef atan2
#define atan2(x, y) __ANDOC_TG2(atan2, x, y)
#undef copysign
#define copysign(x, y) __ANDOC_TG2(copysign, x, y)
#undef fdim
#define fdim(x, y) __ANDOC_TG2(fdim, x, y)
#undef fmax
#define fmax(x, y) __ANDOC_TG2(fmax, x, y)
#undef fmin
#define fmin(x, y) __ANDOC_TG2(fmin, x, y)
#undef fmod
#define fmod(x, y) __ANDOC_TG2(fmod, x, y)
#undef hypot
#define hypot(x, y) __ANDOC_TG2(hypot, x, y)
#undef nextafter
#define nextafter(x, y) __ANDOC_TG2(nextafter, x, y)
#undef remainder
#define remainder(x, y) __ANDOC_TG2(remainder, x, y)
#undef fma
#define fma(x, y, z) __ANDOC_TG3(fma, x, y, z)
#undef remquo
#define remquo(x, y, quo) __ANDOC_TG_CALL(remquo, __ANDOC_TG(x) + __ANDOC_TG(y))(x, y, quo)
#undef frexp
#define frexp(x, y) __ANDOC_TG_CALL(frexp, x)(x, y)
#undef ldexp
#define ldexp(x, y) __ANDOC_TG_CALL(ldexp, x)(x, y)
#undef scalbn
#define scalbn(x, y) __ANDOC_TG_CALL(scalbn, x)(x, y)
#undef scalbln
#define scalbln(x, y) __ANDOC_TG_CALL(scalbln, x)(x, y)
#undef nexttoward
#define nexttoward(x, y) __ANDOC_TG_CALL(nexttoward, x)(x, y)

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L
#define __STDC_VERSION_TGMATH_H__ 202311L
#undef acospi
#define acospi(x) __ANDOC_TG1(acospi, x)
#undef asinpi
#define asinpi(x) __ANDOC_TG1(asinpi, x)
#undef atanpi
#define atanpi(x) __ANDOC_TG1(atanpi, x)
#undef cospi
#define cospi(x) __ANDOC_TG1(cospi, x)
#undef sinpi
#define sinpi(x) __ANDOC_TG1(sinpi, x)
#undef tanpi
#define tanpi(x) __ANDOC_TG1(tanpi, x)
#undef exp10
#define exp10(x) __ANDOC_TG1(exp10, x)
#undef exp10m1
#define exp10m1(x) __ANDOC_TG1(exp10m1, x)
#undef exp2m1
#define exp2m1(x) __ANDOC_TG1(exp2m1, x)
#undef log10p1
#define log10p1(x) __ANDOC_TG1(log10p1, x)
#undef log2p1
#define log2p1(x) __ANDOC_TG1(log2p1, x)
#undef logp1
#define logp1(x) __ANDOC_TG1(logp1, x)
#undef rsqrt
#define rsqrt(x) __ANDOC_TG1(rsqrt, x)
#undef roundeven
#define roundeven(x) __ANDOC_TG1(roundeven, x)
#undef nextup
#define nextup(x) __ANDOC_TG1(nextup, x)
#undef nextdown
#define nextdown(x) __ANDOC_TG1(nextdown, x)
#undef llogb
#define llogb(x) __ANDOC_TG1(llogb, x)
#undef atan2pi
#define atan2pi(x, y) __ANDOC_TG2(atan2pi, x, y)
#undef powr
#define powr(x, y) __ANDOC_TG2(powr, x, y)
#undef fmaximum
#define fmaximum(x, y) __ANDOC_TG2(fmaximum, x, y)
#undef fminimum
#define fminimum(x, y) __ANDOC_TG2(fminimum, x, y)
#undef fmaximum_mag
#define fmaximum_mag(x, y) __ANDOC_TG2(fmaximum_mag, x, y)
#undef fminimum_mag
#define fminimum_mag(x, y) __ANDOC_TG2(fminimum_mag, x, y)
#undef fmaximum_num
#define fmaximum_num(x, y) __ANDOC_TG2(fmaximum_num, x, y)
#undef fminimum_num
#define fminimum_num(x, y) __ANDOC_TG2(fminimum_num, x, y)
#undef fmaximum_mag_num
#define fmaximum_mag_num(x, y) __ANDOC_TG2(fmaximum_mag_num, x, y)
#undef fminimum_mag_num
#define fminimum_mag_num(x, y) __ANDOC_TG2(fminimum_mag_num, x, y)
#undef compoundn
#define compoundn(x, n) __ANDOC_TG_CALL(compoundn, x)(x, n)
#undef pown
#define pown(x, n) __ANDOC_TG_CALL(pown, x)(x, n)
#undef rootn
#define rootn(x, n) __ANDOC_TG_CALL(rootn, x)(x, n)
#undef fromfp
#define fromfp(x, r, w)                                                        \
  _Generic((x), float: __ANDOC_fromfp(f), long double: __ANDOC_fromfp(l),          \
           __ANDOC_TG_NOT_COMPLEX, default: __ANDOC_fromfp())(x, r, w)
#undef fromfpx
#define fromfpx(x, r, w)                                                        \
  _Generic((x), float: __ANDOC_fromfpx(f), long double: __ANDOC_fromfpx(l),          \
           __ANDOC_TG_NOT_COMPLEX, default: __ANDOC_fromfpx())(x, r, w)
#undef ufromfp
#define ufromfp(x, r, w)                                                        \
  _Generic((x), float: __ANDOC_ufromfp(f), long double: __ANDOC_ufromfp(l),          \
           __ANDOC_TG_NOT_COMPLEX, default: __ANDOC_ufromfp())(x, r, w)
#undef ufromfpx
#define ufromfpx(x, r, w)                                                        \
  _Generic((x), float: __ANDOC_ufromfpx(f), long double: __ANDOC_ufromfpx(l),          \
           __ANDOC_TG_NOT_COMPLEX, default: __ANDOC_ufromfpx())(x, r, w)
#if defined(__GLIBC__) && !defined(__ANDOC_POSIX__)    /* the names <math.h> gives them */
#define __ANDOC_fromfp(s) __andoc_c23_fromfp##s
#define __ANDOC_fromfpx(s) __andoc_c23_fromfpx##s
#define __ANDOC_ufromfp(s) __andoc_c23_ufromfp##s
#define __ANDOC_ufromfpx(s) __andoc_c23_ufromfpx##s
#else
#define __ANDOC_fromfp(s) fromfp##s
#define __ANDOC_fromfpx(s) fromfpx##s
#define __ANDOC_ufromfp(s) ufromfp##s
#define __ANDOC_ufromfpx(s) ufromfpx##s
#endif

/* The narrowing functions differ only for long double arguments. */
#define __ANDOC_TG_NARROW(f, type) \
  _Generic((type), long double: f##l, __ANDOC_TG_NOT_COMPLEX, default: f)
#undef fadd
#define fadd(x, y) __ANDOC_TG_NARROW(fadd, __ANDOC_TG(x) + __ANDOC_TG(y))(x, y)
#undef dadd
#define dadd(x, y) daddl(x, y)
#undef fsub
#define fsub(x, y) __ANDOC_TG_NARROW(fsub, __ANDOC_TG(x) + __ANDOC_TG(y))(x, y)
#undef dsub
#define dsub(x, y) dsubl(x, y)
#undef fmul
#define fmul(x, y) __ANDOC_TG_NARROW(fmul, __ANDOC_TG(x) + __ANDOC_TG(y))(x, y)
#undef dmul
#define dmul(x, y) dmull(x, y)
#undef fdiv
#define fdiv(x, y) __ANDOC_TG_NARROW(fdiv, __ANDOC_TG(x) + __ANDOC_TG(y))(x, y)
#undef ddiv
#define ddiv(x, y) ddivl(x, y)
#undef fsqrt
#define fsqrt(x) __ANDOC_TG_NARROW(fsqrt, x)(x)
#undef dsqrt
#define dsqrt(x) dsqrtl(x)
#undef ffma
#define ffma(x, y, z) __ANDOC_TG_NARROW(ffma, __ANDOC_TG(x) + __ANDOC_TG(y) + __ANDOC_TG(z))(x, y, z)
#undef dfma
#define dfma(x, y, z) dfmal(x, y, z)
#endif

#endif
