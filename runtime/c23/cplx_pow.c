/* cplx_pow.c - cpow. */
#ifndef T
#define CPLX_FILE "cplx_pow.c"
#include "cplx.h"
#include "cplx_each.h"

float _Complex cpowf(float _Complex z, float _Complex w) {
  return (float _Complex)cpow((double _Complex)z, (double _Complex)w);
}
#if __LDBL_MANT_DIG__ == 53
long double _Complex cpowl(long double _Complex z, long double _Complex w) {
  return (long double _Complex)cpow((double _Complex)z, (double _Complex)w);
}
#endif

#else

/* z to the power n by multiplication: exact while the products are. Returns 0
 * if something left the range on the way. */
#define small_power T_(small_power)
static int small_power(T x, T y, int n, T *re, T *im) {
  T a = 1, b = 0, t;
  for (int m = n < 0 ? -n : n;;) {
    if (m & 1) {
      t = a * x - b * y;
      b = a * y + b * x;
      a = t;
    }
    m >>= 1;
    if (!m)
      break;
    t = (x - y) * (x + y);
    y = 2 * x * y;
    x = t;
  }
  T h = F(hypot)(a, b);
  if (!(h > SQRT_MIN && h < SQRT_MAX))
    return 0;
  if (n < 0) {
    a = a / h / h;
    b = -b / h / h;
  }
  *re = a;
  *im = b;
  return 1;
}

CT F(cpow)(CT z, CT w) {
  T x, y, c, d;
  parts(z, &x, &y);
  parts(w, &c, &d);
  if (c == 0 && d == 0)
    return 1;
  if (x == 0 && y == 0 && c > 0 && !is_inf(c) && d == d && !is_inf(d))
    return 0;
  if (d == 0) {
    /* A real exponent */
    if (y == 0 && x > 0)
      return cx(F(pow)(x, c), F(copysign)(1, c) * y);
    if (c >= -64 && c <= 64 && c == (int)c) {
      T re, im;
      if (small_power(x, y, (int)c, &re, &im))
        return cx(re, im);
    }
  }
  /* exp(w log(z)); a zero factor counts more than an infinite one. */
  CT l = F(clog)(z);
  T r = __real__ l, a = __imag__ l;
  if (d == 0) {
    /* An error of h counts c times in the power, one of r counts c * r times. */
    T h = F(hypot)(x, y), m = F(pow)(h, c);
    if (mag(r) > 1 && h >= MIN && h <= MAX && m >= MIN && m <= MAX)
      return cx(m * F(cos)(c * a), m * F(sin)(c * a));
    return F(cexp)(cx(c * r, c * a));
  }
  if (c == 0)
    return F(cexp)(cx(-d * a, d * r));
  return F(cexp)(cx(c * r - d * a, d * r + c * a));
}

#endif
