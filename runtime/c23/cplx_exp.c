/* cplx_exp.c - cexp, the hyperbolic and the trigonometric functions. */
#ifndef T
#define CPLX_FILE "cplx_exp.c"
#include "cplx.h"
#include "cplx_each.h"
CPLX_FLOAT1(cexp) CPLX_FLOAT1(ccosh) CPLX_FLOAT1(csinh) CPLX_FLOAT1(ctanh)
CPLX_FLOAT1(ccos) CPLX_FLOAT1(csin) CPLX_FLOAT1(ctan)
CPLX_LONG1(cexp) CPLX_LONG1(ccosh) CPLX_LONG1(csinh) CPLX_LONG1(ctanh)
CPLX_LONG1(ccos) CPLX_LONG1(csin) CPLX_LONG1(ctan)
#else

/* f * exp(x) * (c + s i) for finite x, f = 1 or 1/2. exp(x) alone may leave the range when the
 * products do not, so part of it goes into c and s first; the subtractions are
 * exact. */
#define scaled_exp T_(scaled_exp)
static CT scaled_exp(T f, T x, T c, T s) {
  T after = 1;
  /* s may be as small as the smallest subnormal */
  for (int i = 0; i < 3 && x > K; i++) {
    x -= K;
    c *= E_K;
    s *= E_K;
  }
  if (x > K)
    x = K;    /* the products overflow anyway */
  if (x < -K) {
    x += K;
    after = E_MK;
    if (x < -K)
      x = -K;
  }
  T e = F(exp)(x) * f;
  return cx(e * c * after, e * s * after);
}

CT F(cexp)(CT z) {
  T x, y;
  parts(z, &x, &y);
  if (y == 0)
    return cx(F(exp)(x), y);
  if (y != y || is_inf(y)) {
    if (is_inf(x))
      return x < 0 ? cx(0, F(copysign)(0, y)) : cx(x, y - y);
    return cx(y - y, y - y);
  }
  T c = F(cos)(y), s = F(sin)(y);
  if (x != x || is_inf(x)) {
    T e = F(exp)(x);
    return cx(e * c, e * s);
  }
  return scaled_exp(1, x, c, s);
}

CT F(ccosh)(CT z) {
  T x, y;
  parts(z, &x, &y);
  if (y == 0)
    return cx(F(cosh)(x), F(copysign)(1, x) * y);
  if (y != y || is_inf(y)) {
    if (x == 0)
      return cx(y - y, x);
    return cx(is_inf(x) ? mag(x) : y - y, y - y);
  }
  T c = F(cos)(y), s = F(sin)(y);
  if (mag(x) > K && !is_inf(x))
    return scaled_exp(0.5, mag(x), c, F(copysign)(1, x) * s);
  return cx(F(cosh)(x) * c, F(sinh)(x) * s);
}

CT F(csinh)(CT z) {
  T x, y;
  parts(z, &x, &y);
  if (y == 0)
    return cx(F(sinh)(x), y);
  if (y != y || is_inf(y))
    return cx(x == 0 || is_inf(x) ? x : y - y, y - y);
  T c = F(cos)(y), s = F(sin)(y);
  if (mag(x) > K && !is_inf(x))
    return scaled_exp(0.5, mag(x), F(copysign)(1, x) * c, s);
  return cx(F(sinh)(x) * c, F(cosh)(x) * s);
}

CT F(ctanh)(CT z) {
  T x, y;
  parts(z, &x, &y);
  if (y == 0)
    return cx(F(tanh)(x), y);
  if (is_inf(x)) {
    T zero = 0;
    if (y == y && !is_inf(y))
      zero = F(copysign)(0, F(sin)(y) * F(cos)(y));
    return cx(F(copysign)(1, x), zero);
  }
  if (x == 0)
    return cx(x, F(tan)(y));
  if (x != x || y != y || is_inf(y))
    return cx((x - x) + (y - y), (x - x) + (y - y));
  if (mag(x) > TANH_ONE) {
    T e = F(exp)(-mag(x));
    return cx(F(copysign)(1, x), 4 * F(sin)(y) * F(cos)(y) * e * e);
  }
  /* In terms of t = tan(y): the quotient (sinh cosh (1 + t^2) + t i) /
   * (1 + (1 + t^2) sinh^2) has sums of positive terms only. */
  T t = F(tan)(y), s = F(sinh)(x), c = F(cosh)(x);
  T b = 1 + t * t;
  T d = 1 + b * s * s;
  return cx(b * c * s / d, t / d);
}

/* cos(z) = cosh(iz), sin(z) = -i sinh(iz), tan(z) = -i tanh(iz); the last two
 * functions are odd, which leaves exchanging the parts. */
#define swapped T_(swapped)
static CT swapped(CT z) { return cx(__imag__ z, __real__ z); }

CT F(ccos)(CT z) { return F(ccosh)(cx(-__imag__ z, __real__ z)); }
CT F(csin)(CT z) { return swapped(F(csinh)(swapped(z))); }
CT F(ctan)(CT z) { return swapped(F(ctanh)(swapped(z))); }

#endif
