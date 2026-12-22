/* math.c - the math functions ucrtbase.dll does not export.
 *
 * ucrt exports the double functions and the float forms it has (sinf, powf,
 * ...). On Windows long double has double's format, so the long double
 * functions are the double ones, and fabsf, hypotf, frexpf and ldexpf are
 * forwarded to the double versions and rounded. */
#include <math.h>

float fabsf(float x) { return (float)fabs((double)x); }

float hypotf(float x, float y) { return (float)hypot((double)x, (double)y); }

float frexpf(float value, int *exp) { return (float)frexp((double)value, exp); }

float ldexpf(float x, int exp) { return (float)ldexp((double)x, exp); }

long double acosl(long double x) { return acos((double)x); }
long double asinl(long double x) { return asin((double)x); }
long double atanl(long double x) { return atan((double)x); }
long double cosl(long double x) { return cos((double)x); }
long double sinl(long double x) { return sin((double)x); }
long double tanl(long double x) { return tan((double)x); }
long double coshl(long double x) { return cosh((double)x); }
long double sinhl(long double x) { return sinh((double)x); }
long double tanhl(long double x) { return tanh((double)x); }
long double expl(long double x) { return exp((double)x); }
long double logl(long double x) { return log((double)x); }
long double log10l(long double x) { return log10((double)x); }
long double ceill(long double x) { return ceil((double)x); }
long double fabsl(long double x) { return fabs((double)x); }
long double floorl(long double x) { return floor((double)x); }
long double sqrtl(long double x) { return sqrt((double)x); }
long double atan2l(long double x, long double y) { return atan2((double)x, (double)y); }
long double fmodl(long double x, long double y) { return fmod((double)x, (double)y); }
long double hypotl(long double x, long double y) { return hypot((double)x, (double)y); }
long double powl(long double x, long double y) { return pow((double)x, (double)y); }
long double frexpl(long double value, int *exp) { return frexp((double)value, exp); }
long double ldexpl(long double x, int exp) { return ldexp((double)x, exp); }
long double modfl(long double value, long double *iptr) { return modf((double)value, (double *)iptr); }
