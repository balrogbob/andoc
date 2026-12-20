/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <math.h>
#include <float.h>
int main(void) {
  double v[] = {0.0, -0.0, 1.0, -1.5, 2.5, 3.5, 1e300, 0.1, INFINITY, -INFINITY, NAN, 5e-324, 123456.789};
  for (unsigned i = 0; i < sizeof v / sizeof *v; i++) { double x = v[i];
    printf("%d%d%d%d%d%d ", !!isnan(x), !!isinf(x), !!isfinite(x), !!isnormal(x), !!signbit(x), fpclassify(x));
    printf("%g %g %g %g %g %g ", floor(x), ceil(x), trunc(x), round(x), rint(x), fabs(x));
    printf("%ld %lld %ld ", isfinite(x) && fabs(x) < 1e18 ? lrint(x) : 0, isfinite(x) && fabs(x) < 1e18 ? llround(x) : 0, isfinite(x) && fabs(x) < 1e18 ? lround(x) : 0);
    printf("%g %g\n", fmod(x, 3), copysign(1.0, x)); }
  printf("%.15g %.15g %.15g %.15g\n", sqrt(2), cbrt(27), pow(2, 0.5), hypot(3, 4));
  printf("%.15g %.15g %.15g %.15g\n", exp(1), log(10), log2(8), log10(1000));
  printf("%.12g %.12g %.12g %.12g\n", sin(1), cos(1), tan(1), atan2(1, 2));
  printf("%.12g %.12g %.12g\n", sinh(1), cosh(1), tanh(1));
  printf("%.12g %.12g %.12g\n", asin(0.5), acos(0.5), atan(0.5));
  { int e; double m = frexp(48.0, &e); printf("%g %d %g %g\n", m, e, ldexp(0.75, 6), scalbn(1.0, 10)); double ip; double fr = modf(-3.75, &ip); printf("%g %g\n", ip, fr); }
  printf("%g %g %g %g\n", fmax(1, NAN), fmin(1, 2), fdim(5, 3), fma(2, 3, 4));
  printf("%g %g %g\n", remainder(7, 2), nextafter(1, 2) - 1, expm1(1e-10) * 1e10);
  printf("%.7g %.7g %.7g %.7g\n", sqrtf(2.0f), sinf(1.0f), powf(2.0f, 0.5f), floorf(-1.5f));
  printf("%.15g %.15g\n", erf(0.5), tgamma(5.5));
  printf("%.15g\n", lgamma(10.5));
  printf("%.15g %.15g %.15g\n", log1p(1e-5), asinh(1), atanh(0.5));
  printf("%g %g %g\n", pow(0, 0), pow(-8, 1.0/3), pow(2, 1024));
  printf("%g %g\n", exp(1000), log(0));
  printf("%d %d\n", DBL_DIG, FLT_DIG);
  printf("OK\n");
  return 0;
}
