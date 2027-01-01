/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_math.c - the math.h pieces ucrtbase.dll does not provide with the LP64
 * signatures: functions with a `long` result or argument (ucrt's long is 32 bits),
 * the classification helpers, and the long double / float forms ucrt lacks
 * (long double is double here). Everything else in math.h is a direct ucrt import. */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include "libc_internal.h"

#undef isnan
#undef isinf
#undef isfinite
#undef signbit
signed int signgam;

static uint64_t dbits(double d) {
  uint64_t u;
  memcpy(&u, &d, 8);
  return u;
}
static uint32_t fbits(float f) {
  uint32_t u;
  memcpy(&u, &f, 4);
  return u;
}

int __fpclassify(double d) {
  uint64_t u = dbits(d) & 0x7fffffffffffffffull;
  if (u == 0) return FP_ZERO;
  if (u < 0x0010000000000000ull) return FP_SUBNORMAL;
  if (u < 0x7ff0000000000000ull) return FP_NORMAL;
  return u == 0x7ff0000000000000ull ? FP_INFINITE : FP_NAN;
}
int __fpclassifyf(float f) {
  uint32_t u = fbits(f) & 0x7fffffffu;
  if (u == 0) return FP_ZERO;
  if (u < 0x00800000u) return FP_SUBNORMAL;
  if (u < 0x7f800000u) return FP_NORMAL;
  return u == 0x7f800000u ? FP_INFINITE : FP_NAN;
}
int __isnan(double d) { return (dbits(d) & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
int __isnanf(float f) { return (fbits(f) & 0x7fffffffu) > 0x7f800000u; }
int __isinf(double d) { return (dbits(d) & 0x7fffffffffffffffull) == 0x7ff0000000000000ull; }
int __isinff(float f) { return (fbits(f) & 0x7fffffffu) == 0x7f800000u; }
int __finite(double d) { return (dbits(d) & 0x7fffffffffffffffull) < 0x7ff0000000000000ull; }
int __finitef(float f) { return (fbits(f) & 0x7fffffffu) < 0x7f800000u; }
int __signbit(double d) { return (int)(dbits(d) >> 63); }
int __signbitf(float f) { return (int)(fbits(f) >> 31); }
int __issubnormal(double d) { return __fpclassify(d) == FP_SUBNORMAL; }
int __issubnormalf(float f) { return __fpclassifyf(f) == FP_SUBNORMAL; }
int __isnormal(double d) { return __fpclassify(d) == FP_NORMAL; }
int __isnormalf(float f) { return __fpclassifyf(f) == FP_NORMAL; }
int isnan(double d) { return __isnan(d); }
int isinf(double d) { return __isinf(d) ? (dbits(d) >> 63 ? -1 : 1) : 0; }
int finite(double d) { return __finite(d); }
int isnanf(float f) { return __isnanf(f); }
int isinff(float f) { return __isinff(f) ? (fbits(f) >> 31 ? -1 : 1) : 0; }
int finitef(float f) { return __finitef(f); }
int __iseqsig(double a, double b) { return a == b; }

/* ---- long results ---- */

long lrint(double x) { return (long)llrint(x); }
long lrintf(float x) { return (long)llrintf(x); }
long lrintl(long double x) { return (long)llrint((double)x); }
long lround(double x) { return (long)llround(x); }
long lroundf(float x) { return (long)llroundf(x); }
long lroundl(long double x) { return (long)llround((double)x); }

static int clamp_long(long n) { return n > 100000 ? 100000 : n < -100000 ? -100000 : (int)n; }
double scalbln(double x, long n) { return scalbn(x, clamp_long(n)); }
float scalblnf(float x, long n) { return scalbnf(x, clamp_long(n)); }
long double scalblnl(long double x, long n) { return scalbn((double)x, clamp_long(n)); }

/* ---- float forms ucrt lacks ---- */

float fabsf(float x) {
  uint32_t u = fbits(x) & 0x7fffffffu;
  float r;
  memcpy(&r, &u, 4);
  return r;
}
float hypotf(float x, float y) { return (float)hypot((double)x, (double)y); }
float frexpf(float x, int *e) { return (float)frexp((double)x, e); }
float ldexpf(float x, int e) { return (float)ldexp((double)x, e); }

/* ---- long double forms ---- */

long double acosl(long double x) { return acos((double)x); }
long double asinl(long double x) { return asin((double)x); }
long double atanl(long double x) { return atan((double)x); }
long double atan2l(long double y, long double x) { return atan2((double)y, (double)x); }
long double ceill(long double x) { return ceil((double)x); }
long double coshl(long double x) { return cosh((double)x); }
long double cosl(long double x) { return cos((double)x); }
long double expl(long double x) { return exp((double)x); }
long double fabsl(long double x) { return fabs((double)x); }
long double floorl(long double x) { return floor((double)x); }
long double fmodl(long double x, long double y) { return fmod((double)x, (double)y); }
long double frexpl(long double x, int *e) { return frexp((double)x, e); }
long double hypotl(long double x, long double y) { return hypot((double)x, (double)y); }
long double ldexpl(long double x, int e) { return ldexp((double)x, e); }
long double log10l(long double x) { return log10((double)x); }
long double logl(long double x) { return log((double)x); }
long double modfl(long double x, long double *ip) {
  double i;
  double f = modf((double)x, &i);
  *ip = i;
  return f;
}
long double powl(long double x, long double y) { return pow((double)x, (double)y); }
long double sinhl(long double x) { return sinh((double)x); }
long double sinl(long double x) { return sin((double)x); }
long double sqrtl(long double x) { return sqrt((double)x); }
long double tanhl(long double x) { return tanh((double)x); }
long double tanl(long double x) { return tan((double)x); }

/* ---- GNU extras ---- */

double exp10(double x) { return pow(10.0, x); }
float exp10f(float x) { return (float)pow(10.0, (double)x); }
double pow10(double x) { return pow(10.0, x); }
void sincos(double x, double *s, double *c) {
  *s = sin(x);
  *c = cos(x);
}
void sincosf(float x, float *s, float *c) {
  *s = sinf(x);
  *c = cosf(x);
}
