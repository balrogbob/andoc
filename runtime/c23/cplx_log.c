/* cplx_log.c - clog. */
#ifndef T
#define CPLX_FILE "cplx_log.c"
#include "cplx.h"
#include "cplx_each.h"
CPLX_FLOAT1(clog)
CPLX_LONG1(clog)
#else

/* log(hypot(x, y)) */
#define log_abs T_(log_abs)
static T log_abs(T x, T y) {
  T a = mag(x), b = mag(y);
  if (a < b) {
    T t = a;
    a = b;
    b = t;
  }
  if (b == 0)
    return F(log)(a);
  if (a >= 0.25 && a <= 2) {
    /* Near 1 the logarithm needs what rounding the absolute value loses. */
    T d = unit_distance(a, b);
    if (d >= -0.75 && d <= 3)
      return F(log1p)(d) / 2;
  }
  if (a > MAX / 4 && a <= MAX)
    return F(log)(F(hypot)(a / 4, b / 4)) + 2 * LN2_HI;
  if (a < MIN / EPS)
    return F(log)(F(hypot)(a / (EPS * EPS), b / (EPS * EPS))) + F(log)(EPS) * 2;
  return F(log)(F(hypot)(a, b));
}

CT F(clog)(CT z) {
  T x, y;
  parts(z, &x, &y);
  return cx(log_abs(x, y), F(atan2)(y, x));
}

#endif
