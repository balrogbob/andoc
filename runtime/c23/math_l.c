/* math_l.c - the C23 <math.h> functions for long double, and the narrower
 * results of long double operands. long double is binary128 (Android, aarch64),
 * the x87 format (x86_64 Linux) or binary64 (Windows). */
#include "c23.h"
#include "math_decl.h"

#if __LDBL_MANT_DIG__ == 53

#define L1(n) long double n##l(long double x) { return n((double)x); }
#define L2(n) long double n##l(long double x, long double y) { return n((double)x, (double)y); }
#define LN(n) long double n##l(long double x, long long n_) { return n((double)x, n_); }
#define LL(n) \
  long double FROMFP_L(n)(long double x, int r, unsigned w) { return FROMFP_NAME(n)((double)x, r, w); }

L1(roundeven) L1(nextup) L1(nextdown)
L2(fmaximum) L2(fminimum) L2(fmaximum_mag) L2(fminimum_mag)
L2(fmaximum_num) L2(fminimum_num) L2(fmaximum_mag_num) L2(fminimum_mag_num)
L1(exp10) L1(exp2m1) L1(exp10m1) L1(logp1) L1(log2p1) L1(log10p1) L1(rsqrt)
L1(sinpi) L1(cospi) L1(tanpi) L1(asinpi) L1(acospi) L1(atanpi) L2(atan2pi)
L2(powr) LN(pown) LN(rootn) LN(compoundn)
LL(fromfp) LL(fromfpx) LL(ufromfp) LL(ufromfpx)

long llogbl(long double x) { return llogb((double)x); }

float faddl(long double x, long double y) { return fadd((double)x, (double)y); }
float fsubl(long double x, long double y) { return fsub((double)x, (double)y); }
float fmull(long double x, long double y) { return fmul((double)x, (double)y); }
float fdivl(long double x, long double y) { return fdiv((double)x, (double)y); }
float fsqrtl(long double x) { return fsqrt((double)x); }
float ffmal(long double x, long double y, long double z) {
  return ffma((double)x, (double)y, (double)z);
}
double daddl(long double x, long double y) { return x + y; }
double dsubl(long double x, long double y) { return x - y; }
double dmull(long double x, long double y) { return x * y; }
double ddivl(long double x, long double y) { return x / y; }
double dsqrtl(long double x) { return sqrt((double)x); }
double dfmal(long double x, long double y, long double z) {
  return fma((double)x, (double)y, (double)z);
}

typedef const double *cdp;
int totalorderl(const long double *x, const long double *y) { return totalorder((cdp)x, (cdp)y); }
int totalordermagl(const long double *x, const long double *y) {
  return totalordermag((cdp)x, (cdp)y);
}
int canonicalizel(long double *cx, const long double *x) {
  return canonicalize((double *)cx, (cdp)x);
}
long double getpayloadl(const long double *x) { return getpayload((cdp)x); }
int setpayloadl(long double *r, long double pl) { return setpayload((double *)r, (double)pl); }
int setpayloadsigl(long double *r, long double pl) {
  return setpayloadsig((double *)r, (double)pl);
}

#else

#define T long double
#define F_(n) n##l
#define F(n) F_(n)
#define BIG 0x1p8191L

#if __LDBL_MANT_DIG__ == 113
#define PI_HI 0x1.921fb54442d18469898cc51701b8p+1L
#define PI_LO 0x1.cd129024e088a67cc74020bbea64p-114L
#define LN2_HI 0x1.62e42fefa39ef35793c7673007e6p-1L
#define LN2_LO (-0x1.2a17e1979b31ace93a4ebe5d148fp-117L)
#define LN10_HI 0x1.26bb1bbb5551582dd4adac5705a6p+1L
#define LN10_LO 0x1.451c51fd9f3b4bbf21d078c3d04p-115L

typedef unsigned __int128 rep;
static rep bits(T x) { return ((union { T d; rep u; }){.d = x}).u; }
static T from_bits(rep u) { return ((union { rep u; T d; }){.u = u}).d; }
#define SIGN ((rep)1 << 127)
#define QUIET ((rep)1 << 111)
#define EXP ((rep)0x7fff << 112)
#define PAYLOAD_BITS 111

static T next_up(T x) {
  rep u = bits(x);
  if (x == 0)
    return from_bits(1);
  return from_bits(u & SIGN ? u - 1 : u + 1);
}
static int is_odd(T x) { return (int)bits(x) & 1; }

#else
#define PI_HI 0x1.921fb54442d1846ap+1L
#define PI_LO (-0x1.d9cceba3f91f1976p-65L)
#define LN2_HI 0x1.62e42fefa39ef358p-1L
#define LN2_LO (-0x1.b0e2633fe0684a86p-67L)
#define LN10_HI 0x1.26bb1bbb5551582ep+1L
#define LN10_LO (-0x1.5a929d47d2cf5d72p-66L)

/* sign and exponent above the 64-bit significand with its integer bit */
typedef unsigned __int128 rep;
typedef union {
  T d;
  struct { uint64_t m; uint16_t se; } p;
} x87;
static rep bits(T x) {
  x87 v = {.d = x};
  return (rep)(v.p.se >> 15) << 127 | (rep)(v.p.se & 0x7fff) << 64 | v.p.m;
}
static T from_bits(rep u) {
  x87 v = {.d = 0};
  v.p.m = (uint64_t)u;
  v.p.se = (uint16_t)((uint16_t)(u >> 64 & 0x7fff) | (uint16_t)(u >> 127) << 15);
  return v.d;
}
#define SIGN ((rep)1 << 127)
#define QUIET ((rep)1 << 62)
#define EXP ((rep)0x7fff << 64 | (rep)1 << 63)
#define PAYLOAD_BITS 62

static T next_up(T x) {
  x87 v = {.d = x};
  if (x == 0)
    return from_bits(1);
  if (!(v.p.se >> 15)) {
    v.p.m++;
    if (v.p.m == 0) {
      v.p.m = 1ULL << 63;
      v.p.se++;
    } else if ((v.p.se & 0x7fff) == 0 && v.p.m >> 63) {
      v.p.se++;                  /* the largest subnormal to the smallest normal */
    }
  } else {
    if (v.p.m == 1ULL << 63 && (v.p.se & 0x7fff) != 0) {
      v.p.se--;
      v.p.m = (v.p.se & 0x7fff) ? ~0ULL : ~0ULL >> 1;
    } else {
      v.p.m--;
    }
  }
  return v.d;
}
static int is_odd(T x) { return ((x87){.d = x}).p.m & 1; }
#endif

static T next_down(T x) { return -next_up(-x); }

#include "math_t.h"

float faddl(T x, T y) { return (float)odd_add(x, y); }
float fsubl(T x, T y) { return (float)odd_add(x, -y); }
float fmull(T x, T y) { return (float)odd_mul(x, y); }
float fdivl(T x, T y) { return (float)odd_div(x, y); }
float fsqrtl(T x) { return (float)odd_sqrt(x); }
float ffmal(T x, T y, T z) { return (float)odd_fma(x, y, z); }
double daddl(T x, T y) { return (double)odd_add(x, y); }
double dsubl(T x, T y) { return (double)odd_add(x, -y); }
double dmull(T x, T y) { return (double)odd_mul(x, y); }
double ddivl(T x, T y) { return (double)odd_div(x, y); }
double dsqrtl(T x) { return (double)odd_sqrt(x); }
double dfmal(T x, T y, T z) { return (double)odd_fma(x, y, z); }

int totalorderl(const T *x, const T *y) {
  rep a = bits(*x), b = bits(*y);
  if ((a ^ b) & SIGN)
    return (a & SIGN) != 0;
  return a & SIGN ? a >= b : a <= b;
}
int totalordermagl(const T *x, const T *y) { return (bits(*x) & ~SIGN) <= (bits(*y) & ~SIGN); }

T getpayloadl(const T *x) {
  if (*x == *x)
    return -1;
  rep p = bits(*x) & (QUIET - 1);
  return (T)(uint64_t)(p >> 64) * 0x1p64L + (T)(uint64_t)p;
}
static int set_payload(T *res, T pl, rep quiet) {
  T hi;
  *res = 0;
  if (!(pl >= 0 && pl < ldexpl(1, PAYLOAD_BITS)) || truncl(pl) != pl || (!quiet && pl == 0))
    return 1;
  hi = truncl(pl / 0x1p64L);
  *res = from_bits(EXP | quiet | (rep)(uint64_t)hi << 64 | (uint64_t)(pl - hi * 0x1p64L));
  return 0;
}
int setpayloadl(T *res, T pl) { return set_payload(res, pl, QUIET); }
int setpayloadsigl(T *res, T pl) { return set_payload(res, pl, 0); }

#endif
