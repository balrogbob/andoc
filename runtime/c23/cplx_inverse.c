/* cplx_inverse.c - the inverse trigonometric and hyperbolic functions. */
#ifndef T
#define CPLX_FILE "cplx_inverse.c"
#include "cplx.h"
#include "cplx_each.h"
CPLX_FLOAT1(cacos) CPLX_FLOAT1(casin) CPLX_FLOAT1(catan)
CPLX_FLOAT1(cacosh) CPLX_FLOAT1(casinh) CPLX_FLOAT1(catanh)
CPLX_LONG1(cacos) CPLX_LONG1(casin) CPLX_LONG1(catan)
CPLX_LONG1(cacosh) CPLX_LONG1(casinh) CPLX_LONG1(catanh)
#else

#define swapped T_(swapped)
static CT swapped(CT z) { return cx(__imag__ z, __real__ z); }

/* For finite x, y >= 0: the real part of asin(x + yi), or of acos if want_acos is
 * set, and in *im the imaginary part of the arc sine, >= 0.
 *
 * The method is that of Hull, Fairgrieve and Tang ("Implementing the complex
 * arcsine and arccosine functions using exception handling", ACM TOMS 23,
 * 1997): with r and s the distances from -1 and 1 and a = (r + s) / 2, the
 * parts are asin(x / a) and log(a + sqrt(a^2 - 1)), rewritten where these lose
 * precision: x / a near 1, a near 1, and squares out of range. */
#define arc T_(arc)
static T arc(T x, T y, int want_acos, T *im) {
  T xp1 = x + 1, xm1 = x - 1, dist = mag(xm1);

  if (y <= EPS * dist) {               /* next to the real axis */
    if (x < 1) {
      *im = y / F(sqrt)((1 - x) * xp1);
      return want_acos ? F(acos)(x) : F(asin)(x);
    }
    if (x < SQRT_MAX) {
      T q = F(sqrt)(xm1 * xp1);
      *im = F(log1p)(xm1 + q);
      return !want_acos ? PI_HI / 2 : y == 0 ? 0 : y / q;
    }
    *im = LN2_HI + F(log)(x);
    return want_acos ? y / x : PI_HI / 2;
  }
  if (x > SQRT_MAX / 8 || y > SQRT_MAX / 8 || x < SQRT_MIN * 8 || y < SQRT_MIN * 8) {
    if (y < SQRT_MIN * 8) {            /* next to 1 */
      T q = F(sqrt)(y);
      *im = q;
      return want_acos ? q : PI_HI / 2 - q;
    }
    if (EPS * y - 1 >= x) {            /* large, next to the imaginary axis */
      *im = LN2_HI + F(log)(y);
      return want_acos ? PI_HI / 2 : x / y;
    }
    if (x > 1) {                       /* large */
      T q = x / y;
      *im = LN2_HI + F(log)(y) + F(log1p)(q * q) / 2;
      return want_acos ? F(atan2)(y, x) : F(atan2)(x, y);
    }
    /* on the imaginary axis, or almost */
    T q = F(sqrt)(1 + y * y);
    *im = F(log1p)(2 * y * (y + q)) / 2;
    return want_acos ? PI_HI / 2 : x / q;
  }

  T r = F(hypot)(xp1, y), s = F(hypot)(xm1, y);
  T a = (r + s) / 2, b = x / a, yy = y * y;
  if (a <= 1.5) {
    /* a - 1, without cancellation */
    T am1 = x < 1 ? (yy / (r + xp1) + yy / (s + dist)) / 2 : (yy / (r + xp1) + (s + dist)) / 2;
    *im = F(log1p)(am1 + F(sqrt)(am1 * (a + 1)));
  } else {
    *im = F(log)(a + F(sqrt)((a - 1) * (a + 1)));
  }
  if (b <= 0.6417)
    return want_acos ? F(acos)(b) : F(asin)(b);
  /* sqrt(a^2 - x^2), without cancellation */
  T q, apx = a + x;
  if (x <= 1)
    q = F(sqrt)(apx * (yy / (r + xp1) + (s + dist)) / 2);
  else
    q = y * F(sqrt)((apx / (r + xp1) + apx / (s + dist)) / 2);
  return want_acos ? F(atan2)(q, x) : F(atan2)(x, q);
}

CT F(cacos)(CT z) {
  T x, y, im;
  parts(z, &x, &y);
  if (is_inf(x) || is_inf(y))
    return cx(F(atan2)(mag(y), x), F(copysign)((T)__builtin_huge_vall(), -y));
  if (x == 0 && y != y)
    return cx(PI_HI / 2, y);
  if (x != x || y != y)
    return cx(x + y, x + y);
  T re = arc(mag(x), mag(y), 1, &im);
  if (x < 0)
    re = PI_HI - (re - PI_LO);
  return cx(re, F(copysign)(im, -y));
}

/* The real part is that of cacos turned by a right angle; only its sign, never
 * negative, has to be chosen. */
CT F(cacosh)(CT z) {
  CT w = F(cacos)(z);
  return cx(mag(__imag__ w), F(copysign)(__real__ w, __imag__ z));
}

CT F(casin)(CT z) {
  T x, y, im;
  parts(z, &x, &y);
  if (is_inf(x) || is_inf(y)) {
    T re = F(atan2)(mag(x), mag(y));
    return cx(F(copysign)(re, x), F(copysign)((T)__builtin_huge_vall(), y));
  }
  if (x == 0 && y != y)
    return z;
  if (x != x || y != y)
    return cx(x + y, x + y);
  T re = arc(mag(x), mag(y), 0, &im);
  return cx(F(copysign)(re, x), F(copysign)(im, y));
}
CT F(casinh)(CT z) { return swapped(F(casin)(swapped(z))); }

CT F(catanh)(CT z) {
  T x, y, re, im;
  parts(z, &x, &y);
  T ax = mag(x), ay = mag(y);
  if (is_inf(x) || is_inf(y))
    return cx(F(copysign)(0, x), y != y ? y : F(copysign)(PI_HI / 2, y));
  if (x == 0 && y != y)
    return z;
  if (x != x || y != y)
    return cx(x + y, x + y);
  T most = ax < ay ? ay : ax;
  int huge = most > 8 / EPS;
  if (huge || most * EPS * most > 64) {
    /* The real part of 1/z: the next term is smaller by z squared, and no log1p
     * of a tiny number is needed. Halves keep the sums in range. */
    if (ax < ay)
      re = ax / 2 / (ay / 2 + ax / 2 * (ax / ay)) / ay;
    else
      re = 0.5 / (ax / 2 + ay / 2 * (ay / ax));
  } else {
    T xm1 = 1 - ax;
    if (xm1 == 0 && ay < EPS && ay > 0)
      re = (LN2_HI - F(log)(ay)) / 2;
    else
      re = F(log1p)(4 * ax / (xm1 * xm1 + ay * ay)) / 4;
  }
  if (huge)
    im = PI_HI / 2;     /* a quarter turn, less about 1/|z| */
  else
    im = F(atan2)(2 * ay, 0 - unit_distance(ax, ay)) / 2;    /* +0 at 1 */
  return cx(F(copysign)(re, x), F(copysign)(im, y));
}
CT F(catan)(CT z) { return swapped(F(catanh)(swapped(z))); }

#endif
