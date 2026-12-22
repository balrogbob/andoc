/* cplx_sqrt.c - csqrt, with the cut along the negative real axis. */
#ifndef T
#define CPLX_FILE "cplx_sqrt.c"
#include "cplx.h"
#include "cplx_each.h"
CPLX_FLOAT1(csqrt)
CPLX_LONG1(csqrt)
#else

CT F(csqrt)(CT z) {
  T x, y, back = 1;
  parts(z, &x, &y);
  if (is_inf(y))
    return cx((T)__builtin_huge_vall(), y);
  if (is_inf(x)) {
    T other = y != y ? y : 0;
    return x > 0 ? cx(x, F(copysign)(other, y)) : cx(other, F(copysign)(x, y));
  }
  if (x != x || y != y)
    return cx(x + y, x + y);
  if (y == 0)
    return x >= 0 ? cx(F(sqrt)(mag(x)), y) : cx(0, F(copysign)(F(sqrt)(-x), y));

  /* Keep the sum below in range, and small values away from the subnormals. */
  T ax = mag(x), ay = mag(y);
  if (ax > MAX / 8 || ay > MAX / 8) {
    ax /= 16;
    ay /= 16;
    back = 4;
  } else if (ax < MIN / EPS && ay < MIN / EPS) {
    ax *= 1 / (EPS * EPS);
    ay *= 1 / (EPS * EPS);
    back = EPS;
  }
  T t = F(sqrt)((ax + F(hypot)(ax, ay)) / 2);
  T u = ay / (2 * t) * back;
  t *= back;
  return x >= 0 ? cx(t, F(copysign)(u, y)) : cx(u, F(copysign)(t, y));
}

#endif
