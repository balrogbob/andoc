/* math_f.c - the C23 <math.h> functions for float. Those that round a result
 * compute it in double. */
#include "c23.h"
#include "math_decl.h"

#define F1(n) float n##f(float x) { return (float)n(x); }
#define F2(n) float n##f(float x, float y) { return (float)n(x, y); }
#define FN(n) float n##f(float x, long long n_) { return (float)n(x, n_); }

F1(roundeven)
F2(fmaximum) F2(fminimum) F2(fmaximum_mag) F2(fminimum_mag)
F2(fmaximum_num) F2(fminimum_num) F2(fmaximum_mag_num) F2(fminimum_mag_num)
#ifndef __ANDOC_POSIX__
F1(exp10)
#endif
F1(exp2m1) F1(exp10m1) F1(logp1) F1(log2p1) F1(log10p1) F1(rsqrt)
F1(sinpi) F1(cospi) F1(tanpi) F1(asinpi) F1(acospi) F1(atanpi) F2(atan2pi)
F2(powr) FN(pown) FN(rootn) FN(compoundn)

long llogbf(float x) { return llogb(x); }

#define FROM(n)                                               \
  float FROMFP_F(n)(float x, int rnd, unsigned width) {       \
    return (float)FROMFP_NAME(n)(x, rnd, width);              \
  }
FROM(fromfp) FROM(fromfpx) FROM(ufromfp) FROM(ufromfpx)

static uint32_t bits(float x) { return ((union { float d; uint32_t u; }){.d = x}).u; }
static float from_bits(uint32_t u) { return ((union { uint32_t u; float d; }){.u = u}).d; }
#define SIGN (1u << 31)

float nextupf(float x) {
  uint32_t u = bits(x);
  if (x != x)
    return x + x;
  if (x == __builtin_huge_valf())
    return x;
  return x == 0 ? from_bits(1) : from_bits(u & SIGN ? u - 1 : u + 1);
}
float nextdownf(float x) { return x != x ? x + x : -nextupf(-x); }

static int32_t order(uint32_t u) { return (int32_t)(u ^ (u & SIGN ? ~SIGN : 0)); }
int totalorderf(const float *x, const float *y) { return order(bits(*x)) <= order(bits(*y)); }
int totalordermagf(const float *x, const float *y) {
  return (bits(*x) & ~SIGN) <= (bits(*y) & ~SIGN);
}
int canonicalizef(float *cx, const float *x) {
  *cx = *x * 1;
  return 0;
}

#define QUIET (1u << 22)
#define EXP (0xffu << 23)
float getpayloadf(const float *x) {
  return *x == *x ? -1 : (float)(int32_t)(bits(*x) & (QUIET - 1));
}
static int set_payload(float *res, float pl, uint32_t quiet) {
  *res = 0;
  if (!(pl >= 0 && pl < 0x1p22f) || trunc(pl) != pl || (!quiet && pl == 0))
    return 1;
  *res = from_bits(EXP | quiet | (uint32_t)pl);
  return 0;
}
int setpayloadf(float *res, float pl) { return set_payload(res, pl, QUIET); }
int setpayloadsigf(float *res, float pl) { return set_payload(res, pl, 0); }
