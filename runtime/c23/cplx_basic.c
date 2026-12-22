/* cplx_basic.c - parts, conjugate, absolute value, argument and projection. */
#ifndef T
#define CPLX_FILE "cplx_basic.c"
#include "cplx.h"
#include "cplx_each.h"

float cabsf(float _Complex z) { return (float)cabs((double _Complex)z); }
float cargf(float _Complex z) { return (float)carg((double _Complex)z); }
float crealf(float _Complex z) { return __real__ z; }
float cimagf(float _Complex z) { return __imag__ z; }
float _Complex conjf(float _Complex z) { return __builtin_complex(__real__ z, -__imag__ z); }
CPLX_FLOAT1(cproj)
#if __LDBL_MANT_DIG__ == 53
long double cabsl(long double _Complex z) { return cabs((double _Complex)z); }
long double cargl(long double _Complex z) { return carg((double _Complex)z); }
long double creall(long double _Complex z) { return __real__ z; }
long double cimagl(long double _Complex z) { return __imag__ z; }
long double _Complex conjl(long double _Complex z) {
  return __builtin_complex(__real__ z, -__imag__ z);
}
CPLX_LONG1(cproj)
#endif

#else

T F(cabs)(CT z) {
  T x, y;
  parts(z, &x, &y);
  return F(hypot)(x, y);
}
T F(carg)(CT z) {
  T x, y;
  parts(z, &x, &y);
  return F(atan2)(y, x);
}
T F(creal)(CT z) { return __real__ z; }
T F(cimag)(CT z) { return __imag__ z; }
CT F(conj)(CT z) { return cx(__real__ z, -__imag__ z); }
CT F(cproj)(CT z) {
  T x, y;
  parts(z, &x, &y);
  if (is_inf(x) || is_inf(y))
    return cx((T)__builtin_huge_vall(), F(copysign)(0, y));
  return z;
}

#endif
