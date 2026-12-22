/* math_d.c - the C23 <math.h> functions for double that a C library may lack,
 * and the float results of double operands. See math_t.h. */
#include "c23.h"
#include "math_decl.h"

#ifdef __ANDOC_POSIX__
#define HAVE_EXP10    /* libc_math.c has exp10 and exp10f */
#endif
#define T double
#define F(n) n
#define BIG 0x1p511
#define PI_HI 0x1.921fb54442d18p+1
#define PI_LO 0x1.1a62633145c07p-53
#define LN2_HI 0x1.62e42fefa39efp-1
#define LN2_LO 0x1.abc9e3b39803fp-56
#define LN10_HI 0x1.26bb1bbb55516p+1
#define LN10_LO (-0x1.f48ad494ea3e9p-53)

static uint64_t bits(double x) { return ((union { double d; uint64_t u; }){.d = x}).u; }
static double from_bits(uint64_t u) { return ((union { uint64_t u; double d; }){.u = u}).d; }
#define SIGN (1ULL << 63)

static double next_up(double x) {
  uint64_t u = bits(x);
  if (x == 0)
    return from_bits(1);
  return from_bits(u & SIGN ? u - 1 : u + 1);
}
static double next_down(double x) { return -next_up(-x); }
static int is_odd(double x) { return bits(x) & 1; }

#include "math_t.h"

float fadd(double x, double y) { return (float)odd_add(x, y); }
float fsub(double x, double y) { return (float)odd_add(x, -y); }
float fmul(double x, double y) { return (float)odd_mul(x, y); }
float fdiv(double x, double y) { return (float)odd_div(x, y); }
float fsqrt(double x) { return (float)odd_sqrt(x); }
float ffma(double x, double y, double z) { return (float)odd_fma(x, y, z); }

static int64_t order(uint64_t u) { return (int64_t)(u ^ (u & SIGN ? ~SIGN : 0)); }
int totalorder(const double *x, const double *y) { return order(bits(*x)) <= order(bits(*y)); }
int totalordermag(const double *x, const double *y) {
  return (bits(*x) & ~SIGN) <= (bits(*y) & ~SIGN);
}

#define QUIET (1ULL << 51)
#define EXP (0x7ffULL << 52)
double getpayload(const double *x) {
  return *x == *x ? -1 : (double)(int64_t)(bits(*x) & (QUIET - 1));
}
static int set_payload(double *res, double pl, uint64_t quiet) {
  *res = 0;
  if (!(pl >= 0 && pl < 0x1p51) || trunc(pl) != pl || (!quiet && pl == 0))
    return 1;
  *res = from_bits(EXP | quiet | (uint64_t)pl);
  return 0;
}
int setpayload(double *res, double pl) { return set_payload(res, pl, QUIET); }
int setpayloadsig(double *res, double pl) { return set_payload(res, pl, 0); }
