/* math_t.h - the C23 <math.h> functions for one type, included by math_d.c
 * (T double) and math_l.c (T long double). The float functions are computed in
 * double by math_f.c.
 *
 * The including file defines T, F(name), P (precision in bits), the bit-level
 * helpers next_up(x), next_down(x), is_odd(x) (last significand bit), and the
 * constants BIG (a large power of two), PI_HI, PI_LO, LN2_HI, LN2_LO, LN10_HI,
 * LN10_LO. */

typedef struct {
  T hi, lo;
} dd;

static dd two_sum(T a, T b) {
  T s = a + b;
  T bb = s - a;
  return (dd){s, (a - (s - bb)) + (b - bb)};
}

static dd dd_mul(dd a, dd b) {
  T p = a.hi * b.hi;
  if (p == 0 || __builtin_fabsl(p) == __builtin_huge_vall())
    return (dd){p, 0};
  T e = F(fma)(a.hi, b.hi, -p) + (a.hi * b.lo + a.lo * b.hi);
  T s = p + e;
  return (dd){s, e - (s - p)};
}

/* b to the power n (n > 0) */
static dd dd_pow(dd b, unsigned long long n) {
  dd r = {1, 0};
  for (;;) {
    if (n & 1)
      r = dd_mul(r, b);
    n >>= 1;
    if (!n)
      return r;
    b = dd_mul(b, b);
  }
}

static int is_nan(T x) { return x != x; }
static int is_inf(T x) { return x == (T)__builtin_huge_vall() || x == -(T)__builtin_huge_vall(); }
static T mag(T x) { return F(copysign)(x, 1); }
static int neg(T x) { return F(copysign)(1, x) < 0; }

static T domain_error(void) {
  volatile T z = 0;
  RT_ERRNO = RT_EDOM;
  return z / z;
}

static T pole_error(T sign) {
  volatile T z = 0;
  RT_ERRNO = RT_ERANGE;
  return F(copysign)(1, sign) / z;
}

/* ---- nearest integers ---- */

T F(roundeven)(T x) {
  T t = F(trunc)(x);
  if (is_nan(x) || t == x)
    return is_nan(x) ? x + x : x;
  T d = mag(x - t);
  if (d > 0.5 || (d == 0.5 && F(fmod)(t, 2) != 0))
    t += F(copysign)(1, x);
  return F(copysign)(t, x);
}

/* The FP_INT_* directions are 0 to 4: up, down, to zero, to nearest from
 * zero, to nearest. */
static T round_dir(T x, int rnd) {
  T r;
  switch (rnd) {
  case 0: r = F(ceil)(x); break;
  case 1: r = F(floor)(x); break;
  case 2: r = F(trunc)(x); break;
  case 3: r = F(round)(x); break;
  default: r = F(roundeven)(x); break;
  }
  return F(copysign)(r, x);
}

static T from_fp(T x, int rnd, unsigned width, int uns, int exact) {
  if (is_nan(x) || is_inf(x) || width == 0)
    return domain_error();
  T r = round_dir(x, rnd);
  int bits = uns ? (int)(width > 20000 ? 20000 : width) : (int)(width > 20000 ? 20000 : width) - 1;
  T lim = F(ldexp)(1, bits);
  if (r >= lim || (uns ? r < 0 : r < -lim))
    return domain_error();
  if (exact && r != x) {
    volatile T one = 1, tiny = 1 / BIG;
    one += tiny;    /* raises inexact */
  }
  return r;
}

T F(FROMFP_NAME(fromfp))(T x, int rnd, unsigned width) { return from_fp(x, rnd, width, 0, 0); }
T F(FROMFP_NAME(fromfpx))(T x, int rnd, unsigned width) { return from_fp(x, rnd, width, 0, 1); }
T F(FROMFP_NAME(ufromfp))(T x, int rnd, unsigned width) { return from_fp(x, rnd, width, 1, 0); }
T F(FROMFP_NAME(ufromfpx))(T x, int rnd, unsigned width) { return from_fp(x, rnd, width, 1, 1); }

/* The values for 0 and NaN follow those of the C library's ilogb. */
long F(llogb)(T x) {
  int e = F(ilogb)(x);
  if (x == 0 || is_nan(x))
    return e == -__INT_MAX__ - 1 ? -__LONG_MAX__ - 1 : e == __INT_MAX__ ? __LONG_MAX__ : -__LONG_MAX__;
  return is_inf(x) ? __LONG_MAX__ : e;
}

T F(nextup)(T x) { return is_nan(x) ? x + x : x == (T)__builtin_huge_vall() ? x : next_up(x); }
T F(nextdown)(T x) { return is_nan(x) ? x + x : -F(nextup)(-x); }

/* ---- minimum and maximum ---- */

T F(fmaximum)(T x, T y) {
  return x > y ? x : y > x ? y : x == y ? (neg(x) ? y : x) : x + y;
}
T F(fminimum)(T x, T y) {
  return x < y ? x : y < x ? y : x == y ? (neg(x) ? x : y) : x + y;
}
T F(fmaximum_mag)(T x, T y) {
  T a = mag(x), b = mag(y);
  return a > b ? x : b > a ? y : F(fmaximum)(x, y);
}
T F(fminimum_mag)(T x, T y) {
  T a = mag(x), b = mag(y);
  return a < b ? x : b < a ? y : F(fminimum)(x, y);
}

/* The operand that is a number when the other is a NaN. x + y raises invalid
 * for a signaling NaN. */
static T number(T x, T y) {
  volatile T sum = x + y;
  return is_nan(x) ? (is_nan(y) ? sum : y) : x;
}
T F(fmaximum_num)(T x, T y) {
  return is_nan(x) || is_nan(y) ? number(x, y) : F(fmaximum)(x, y);
}
T F(fminimum_num)(T x, T y) {
  return is_nan(x) || is_nan(y) ? number(x, y) : F(fminimum)(x, y);
}
T F(fmaximum_mag_num)(T x, T y) {
  return is_nan(x) || is_nan(y) ? number(x, y) : F(fmaximum_mag)(x, y);
}
T F(fminimum_mag_num)(T x, T y) {
  return is_nan(x) || is_nan(y) ? number(x, y) : F(fminimum_mag)(x, y);
}

/* ---- exponentials and logarithms ---- */

#ifndef HAVE_EXP10
T F(exp10)(T x) { return F(pow)(10, x); }
#endif

/* e to the power x * (hi + lo), less 1, for a product that is not large */
static T expm1_mul(T x, T hi, T lo) {
  if (x == 0)
    return x;
  T y = x * hi;
  T err = F(fma)(x, hi, -y) + x * lo;
  T r = F(expm1)(y);
  return r + err * (r + 1);
}
T F(exp2m1)(T x) { return mag(x) < 1 ? expm1_mul(x, LN2_HI, LN2_LO) : F(exp2)(x) - 1; }
T F(exp10m1)(T x) { return mag(x) < 0.5 ? expm1_mul(x, LN10_HI, LN10_LO) : F(exp10)(x) - 1; }

T F(logp1)(T x) { return F(log1p)(x); }

/* a / (hi + lo) */
static T div_dd(T a, T hi, T lo) {
  T q = a / hi;
  if (q == 0 || is_inf(q))
    return q;
  return q - q * (lo / hi);
}
T F(log2p1)(T x) {
  if (!(x > 1) || is_inf(x))
    return div_dd(F(log1p)(x), LN2_HI, LN2_LO);
  dd s = two_sum(1, x);
  return F(log2)(s.hi) + s.lo / s.hi / LN2_HI;
}
T F(log10p1)(T x) {
  if (!(x > 1) || is_inf(x))
    return div_dd(F(log1p)(x), LN10_HI, LN10_LO);
  dd s = two_sum(1, x);
  return F(log10)(s.hi) + s.lo / s.hi / LN10_HI;
}

/* ---- powers and roots ---- */

T F(rsqrt)(T x) {
  if (x < 0)
    return domain_error();
  if (x == 0)
    return pole_error(x);
  T y = 1 / F(sqrt)(x);
  if (is_nan(x) || is_inf(x))
    return y;
  T h = x * y;
  T r = F(fma)(-h, y, 1) - F(fma)(x, y, -h) * y;
  return y + y * r / 2;
}

T F(pown)(T x, long long n) {
  if (n >= -(1LL << 53) && n <= 1LL << 53)
    return F(pow)(x, (T)n);
  /* two parts that a double holds; the lower one has the parity */
  long long lo = n % (1 << 20);
  return F(pow)(x, (T)(n - lo)) * F(pow)(x, (T)lo);
}

T F(powr)(T x, T y) {
  if (is_nan(x) || is_nan(y))
    return x + y;
  if (x < 0 || ((x == 0 || is_inf(x)) && y == 0) || (x == 1 && is_inf(y)))
    return domain_error();
  return F(pow)(mag(x), y);
}

T F(rootn)(T x, long long n) {
  if (n == 0)
    return domain_error();
  if (is_nan(x))
    return x + x;
  int odd = n & 1;
  if (x == 0)
    return n < 0 ? pole_error(odd ? x : 1) : odd ? x : 0;
  if (x < 0 && !odd)
    return domain_error();
  T a = mag(x), y;
  unsigned long long m = n < 0 ? 0 - (unsigned long long)n : (unsigned long long)n;
  if (is_inf(a)) {
    y = a;
  } else if (m == 1) {
    y = a;
  } else if (m > 512) {
    y = F(pow)(a, 1 / (T)m);
  } else {
    /* a = f * 2^(q*m) with 1/2 <= f < 2^m; one Newton step in twice the
     * precision corrects the rounding of 1/m. */
    int e, k = (int)m;
    T f = F(frexp)(a, &e);
    int q = e >= 0 ? e / k : -((k - 1 - e) / k);
    f = F(ldexp)(f, e - q * k);
    y = F(pow)(f, 1 / (T)k);
    dd p = dd_pow((dd){y, 0}, m);
    y += y * (((f - p.hi) - p.lo) / f) / k;
    y = F(ldexp)(y, q);
  }
  if (n < 0)
    y = 1 / y;
  return x < 0 ? -y : y;
}

T F(compoundn)(T x, long long n) {
  if (x < -1)
    return domain_error();
  if (n == 0)
    return 1;
  if (is_nan(x))
    return x + x;
  if (x == -1)
    return n < 0 ? pole_error(1) : 0;
  if (is_inf(x))
    return n < 0 ? 0 : x;
  dd s = two_sum(1, x);
  unsigned long long m = n;
  if (n < 0) {
    T q = 1 / s.hi;
    s = (dd){q, q * (F(fma)(-q, s.hi, 1) - q * s.lo)};
    m = 0 - m;
  }
  T r = dd_pow(s, m).hi;
  if (r == 0 || is_inf(r))
    RT_ERRNO = RT_ERANGE;
  return r;
}

/* ---- trigonometric functions of multiples of pi ---- */

static T sin_pi(T t) {   /* |t| <= 1/4 */
  T y = t * PI_HI;
  T err = F(fma)(t, PI_HI, -y) + t * PI_LO;
  return F(sin)(y) + err * F(cos)(y);
}
static T cos_pi(T t) {
  T y = t * PI_HI;
  T err = F(fma)(t, PI_HI, -y) + t * PI_LO;
  return F(cos)(y) - err * F(sin)(y);
}
static T tan_pi(T t) {
  T y = t * PI_HI;
  T err = F(fma)(t, PI_HI, -y) + t * PI_LO;
  T r = F(tan)(y);
  return r + err * (1 + r * r);
}

/* |x| = 2k + q/2 + t with |t| <= 1/4; returns t. */
static T quadrant(T x, int *q) {
  T r = F(fmod)(mag(x), 2);
  int k = (int)(r * 2 + 0.5);
  *q = k & 3;
  return r - (T)k / 2;
}

T F(sinpi)(T x) {
  if (is_inf(x))
    return domain_error();
  if (is_nan(x))
    return x + x;
  int q;
  T t = quadrant(x, &q);
  T r = q & 1 ? cos_pi(t) : sin_pi(t);
  if (q & 2)
    r = -r;
  if (r == 0)
    return F(copysign)(0, x);
  return neg(x) ? -r : r;
}

T F(cospi)(T x) {
  if (is_inf(x))
    return domain_error();
  if (is_nan(x))
    return x + x;
  int q;
  T t = quadrant(x, &q);
  T r = q & 1 ? sin_pi(t) : cos_pi(t);
  if (q == 1 || q == 2)
    r = -r;
  return r == 0 ? 0 : r;
}

T F(tanpi)(T x) {
  if (is_inf(x))
    return domain_error();
  if (is_nan(x))
    return x + x;
  T r = F(fmod)(mag(x), 2);
  int odd = r >= 1;
  if (odd)
    r -= 1;
  T v;
  if (r == 0)
    v = odd ? -(T)0 : (T)0;
  else if (r == 0.5)
    v = pole_error(odd ? -1 : 1);
  else if (r < 0.25)
    v = tan_pi(r);
  else if (r <= 0.75)
    v = r == 0.25 ? 1 : r == 0.75 ? -1 : 1 / tan_pi((T)0.5 - r);
  else
    v = tan_pi(r - 1);
  return neg(x) ? -v : v;
}

T F(asinpi)(T x) { return div_dd(F(asin)(x), PI_HI, PI_LO); }
T F(acospi)(T x) { return div_dd(F(acos)(x), PI_HI, PI_LO); }
T F(atanpi)(T x) { return div_dd(F(atan)(x), PI_HI, PI_LO); }
T F(atan2pi)(T y, T x) { return div_dd(F(atan2)(y, x), PI_HI, PI_LO); }

/* ---- narrower results, rounded once ---- */

/* s is a result rounded to nearest and e has the sign of its error (exact
 * minus s): the neighbour with an odd last bit, which rounds to a type with
 * at least two bits less as the exact value would. */
static T to_odd(T s, T e) {
  if (e == 0 || is_nan(e) || is_inf(s) || is_nan(s) || is_odd(s))
    return s;
  return e > 0 ? next_up(s) : next_down(s);
}

static T odd_add(T x, T y) {
  dd s = two_sum(x, y);
  return to_odd(s.hi, s.lo);
}
static T odd_mul(T x, T y) {
  T p = x * y;
  return to_odd(p, F(fma)(x, y, -p));
}
static T odd_div(T x, T y) {
  if (mag(x) < 1 && mag(y) < 1) {   /* keep the remainder from underflowing */
    x *= BIG;
    y *= BIG;
  }
  T q = x / y;
  T r = F(fma)(-q, y, x);
  return to_odd(q, neg(y) ? -r : r);
}
static T odd_sqrt(T x) {
  T s = F(sqrt)(x);
  return to_odd(s, F(fma)(-s, s, x));
}
static T odd_fma(T x, T y, T z) {
  T p = x * y;
  if (is_nan(p) || is_inf(p) || is_nan(z) || is_inf(z))
    return F(fma)(x, y, z);
  dd s = two_sum(p, z);
  if (is_inf(s.hi))
    return F(fma)(x, y, z);
  dd e = two_sum(s.lo, F(fma)(x, y, -p));
  dd r = two_sum(s.hi, e.hi);
  /* r.hi + r.lo + e.lo is exact, |e.lo| <= ulp(r.lo) */
  return to_odd(r.hi, r.lo != 0 ? r.lo + e.lo : e.lo);
}

/* ---- representation ---- */

int F(canonicalize)(T *cx, const T *x) {
  *cx = *x * 1;
  return 0;
}

