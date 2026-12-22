/* Complex numbers: types, constants, conversions, operators and places a value
 * can live in. The calling conventions are tested by tests/abi. */
#include <stdarg.h>
#include "test.h"

typedef float _Complex fc;
typedef double _Complex dc;
typedef long double _Complex lc;

#define SAME(T, e) _Generic((e), T: 1, default: 0)
#define C(a, b) __builtin_complex((double)(a), (double)(b))
#define ASSERT_C(re, im, z) do { dc z_ = (z); ASSERT_DBL(re, __real__ z_); ASSERT_DBL(im, __imag__ z_); } while (0)
#define INF __builtin_inf()
#define NAN __builtin_nan("")

/* --- Types --- */
_Static_assert(SAME(dc, (_Complex double)0) && SAME(dc, (double __complex__)0), "order");
_Static_assert(SAME(lc, (long _Complex double)0) && SAME(lc, (double long _Complex)0), "order");
_Static_assert(SAME(dc, (_Complex)0), "double by default");
_Static_assert(SAME(fc, 1.0fi) && SAME(fc, 1.0if) && SAME(dc, 1.0i) && SAME(dc, 1.0j) && SAME(lc, 1.0iL) &&
               SAME(lc, 0x1p3Li), "constants");
_Static_assert(SAME(fc, (fc)1 + 1.0f) && SAME(fc, 1 + (fc)1) && SAME(dc, (fc)1 + 1.0) && SAME(lc, (fc)1 * 1.0L) &&
               SAME(dc, (fc)1 / (dc)1) && SAME(lc, 1 ? (dc)1 : 1.0L), "common type");
_Static_assert(SAME(double, __real__ (dc)1) && SAME(float, __imag__ (fc)1) && SAME(int, __real__ 1) &&
               SAME(dc, -(dc)1) && SAME(fc, ~(fc)1) && SAME(int, !(dc)1) && SAME(int, (dc)1 == 1), "operators");
_Static_assert(sizeof(fc) == 8 && sizeof(dc) == 16 && sizeof(lc) == 2 * sizeof(long double), "size");
_Static_assert(_Alignof(fc) == 4 && _Alignof(dc) == _Alignof(double) && _Alignof(lc) == _Alignof(long double), "align");
_Static_assert(!__builtin_types_compatible_p(fc, dc) && __builtin_types_compatible_p(dc, const dc), "compatible");
_Static_assert(__builtin_classify_type((dc)0) == 9, "class");

/* --- Constant expressions --- */
_Static_assert(__real__ ((1 + 2i) * (3 + 4i)) == -5 && __imag__ ((1.0 + 2.0i) * (3.0 + 4.0i)) == 10, "*");
_Static_assert((-5.0 + 10.0i) / (3.0 + 4.0i) == 1.0 + 2.0i && 1.0i * 1.0i == -1, "/ ==");
_Static_assert(~(1.0 + 2.0i) == 1.0 - 2.0i && (2.0 + 4.0i) / 2 == 1 + 2.0i && 2 - 1.0i != 2, "~ - !=");
_Static_assert((1.0i ? 1 : 0) && !(0.0i) && (_Bool)1.0i && (int)(3.7 + 9.0i) == 3, "truth");

static dc g1 = 1.0 + 2.0i, g2 = 3, g3 = -1.5i;
static fc gf[3] = {1, 2.0fi, 0.1 + 0.2i};
static lc gl = 1.0L / 3 + 0.1Li;
static struct { char c; dc z; fc f; } gs = {'x', (1 + 1i) * (1 - 1i), 1.0f};
static double gr = 2.5 + 7.0i;
static int gn = 2.5 + 7.0i;
static dc gd = (1e300 + 1e300i) / (2e300 + 0i);     /* no overflow on the way */
static dc gm = 1e200 * (1e-200 + 3e-200i);

static void constants(void) {
  ASSERT_C(1, 2, g1); ASSERT_C(3, 0, g2); ASSERT_C(-0.0, -1.5, g3);
  ASSERT_C(1, 0, gf[0]); ASSERT_C(0, 2, gf[1]);
  ASSERT_TRUE(__real__ gf[2] == 0.1f && __imag__ gf[2] == 0.2f);
  ASSERT_TRUE(__real__ gl == 1.0L / 3 && __imag__ gl == 0.1L);
  ASSERT_C(2, 0, gs.z); ASSERT_C(1, 0, gs.f);
  ASSERT_DBL(2.5, gr); ASSERT(2, gn);
  ASSERT_C(0.5, 0.5, gd); ASSERT_C(1, 3, gm);
  static dc inf = INF * (1.0 + 1.0i), mul = (INF + 1.0i) * (INF + 1.0i), div = 1.0 / (0.0 + 0.0i);
  ASSERT_C(INF, INF, inf); ASSERT_C(INF, INF, mul);
  ASSERT_TRUE(__real__ div == INF);
  dc local = (1.0 + 2.0i) * (3.0 + 4.0i);
  ASSERT_C(-5, 10, local);
}

/* --- Arithmetic --- */
static dc mul(dc a, dc b) { return a * b; }
static dc quot(dc a, dc b) { return a / b; }
static fc mulf(fc a, fc b) { return a * b; }
static fc quotf(fc a, fc b) { return a / b; }
static lc mull(lc a, lc b) { return a * b; }
static lc quotl(lc a, lc b) { return a / b; }

static int is_inf(dc z) {
  double a = __real__ z, b = __imag__ z;
  return a == INF || a == -INF || b == INF || b == -INF;
}

static void arithmetic(void) {
  volatile double one = 1, two = 2, nzero = -0.0;
  dc a = C(one, two), b = C(3, -4);
  ASSERT_C(4, -2, a + b); ASSERT_C(-2, 6, a - b); ASSERT_C(11, 2, a * b); ASSERT_C(-0.2, 0.4, a / b);
  ASSERT_C(-1, -2, -a); ASSERT_C(1, -2, ~a); ASSERT_C(1, 2, +a);
  /* A real operand has no imaginary part, not one that is zero. */
  dc nz = C(nzero, nzero);
  ASSERT_C(1, -0.0, one + nz); ASSERT_C(1, 0.0, one - nz); ASSERT_C(-1, -0.0, nz - one);
  ASSERT_C(-0.0, -0.0, one * nz); ASSERT_C(-0.0, -0.0, nz / one);
  volatile double inf = INF;
  ASSERT_C(INF, NAN, inf * C(1, 0)); ASSERT_C(INF, INF, C(1, 1) / nzero * -1);
  ASSERT_C(2, 4, 2 * a); ASSERT_C(0.5, 1, a / 2); ASSERT_C(2.0 / 5, -4.0 / 5, 2 / a);
  ASSERT_C(3, 2, a + 2); ASSERT_C(-1, 2, a - 2); ASSERT_C(1, -2, 2 - a);
  fc f = a;
  ASSERT_TRUE(mulf(f, f) == C(-3, 4) && quotf(f, f) == 1 && mull(a, a) == C(-3, 4) && quotl(a, a) == 1);
  /* Annex G: an operand with an infinite part is an infinity. */
  ASSERT_TRUE(is_inf(mul(C(INF, NAN), a)) && is_inf(mul(C(INF, INF), C(1, 1))) && is_inf(mul(C(0, 1), C(NAN, INF))));
  ASSERT_TRUE(is_inf(mulf(C(INF, NAN), a)) && is_inf(mull(C(INF, INF), C(1, 1))));
  ASSERT_TRUE(is_inf(quot(a, 0)) && is_inf(quot(C(INF, NAN), a)) && is_inf(quotf(a, 0)) && is_inf(quotl(a, 0)));
  ASSERT_C(0, 0, quot(C(1, 1), C(INF, INF))); ASSERT_C(NAN, NAN, mul(C(NAN, 0), a)); ASSERT_C(NAN, NAN, quot(0, 0));
  /* Intermediate results outside the range */
  ASSERT_C(1, 0, quot(C(1e308, 1e308), C(1e308, 1e308)));
  ASSERT_C(1, 0, quot(C(1e-320, 1e-320), C(1e-320, 1e-320)));
  ASSERT_C(0.5, -0.5, quot(1e-300, C(1e-300, 1e-300)));
  ASSERT_TRUE(quotl((lc)a / 0x1p1000L, (lc)a / 0x1p1000L) == 1);
}

static void comparisons(void) {
  dc a = C(1, 2), b = C(1, 3), z = 0, n = C(NAN, 0);
  ASSERT_TRUE(a == a && a != b && !(a == b) && !(a != a) && a != 1 && C(1, 0) == 1 && 1 == C(1, 0));
  ASSERT_TRUE(n != n && !(n == n) && !z && !!a && C(0, 1) && (a && b) && (z || b) && !(z && a));
  ASSERT_TRUE(C(-0.0, 0) == C(0, -0.0));
  _Bool t = C(0, 1), f = z;
  ASSERT(1, t); ASSERT(0, f);
  int n1 = 0;
  if (z) n1 = 1; else n1 = 2;
  while (a) { a = 0; n1++; }
  for (dc i = C(3, 0); i; i -= 1) n1++;
  do n1++; while (z);
  ASSERT(7, n1);
  ASSERT_C(1, 3, z ? a : b); ASSERT_C(7, 0, n1 ? 7 : b); ASSERT_C(1, 3, z ?: b);
}

/* --- Objects --- */
struct in { int n; dc z; fc f[2]; };
static int calls;
static struct in *next(struct in *p) { calls++; return p; }
static dc count(void) { calls++; return C(calls, -calls); }

static void objects(void) {
  dc z = C(1, 2);
  z += 1; ASSERT_C(2, 2, z);
  z -= 1i; ASSERT_C(2, 1, z);
  z *= z; ASSERT_C(3, 4, z);
  z /= 2; ASSERT_C(1.5, 2, z);
  z *= 2.0f; ASSERT_C(3, 4, z);
  ASSERT_C(3, 4, z++); ASSERT_C(4, 4, z); ASSERT_C(5, 4, ++z); ASSERT_C(5, 4, z--); ASSERT_C(3, 4, --z);
  __real__ z = 7; __imag__ z += 1;
  ASSERT_C(7, 5, z);
  double *p = &__imag__ z, *q = (double *)&z;
  *p = 9; ASSERT_C(7, 9, z); ASSERT_DBL(7, q[0]); ASSERT_DBL(9, q[1]);
  z = C(__imag__ z, __real__ z); ASSERT_C(9, 7, z);          /* a swap */
  z = ~z; ASSERT_C(9, -7, z);
  double r = 3; __real__ r = 4; ASSERT_DBL(4, r); ASSERT_DBL(0, __imag__ r);
  float f = z; ASSERT_DBL(9, f);
  int i = z; ASSERT(9, i);
  i += 1.0i; ASSERT(9, i);
  r *= C(2, 5); ASSERT_DBL(8, r);

  struct in s = {1, C(1, 1), {C(2, 2), 3}}, *sp = &s;
  calls = 0;
  next(sp)->z *= 2; next(sp)->f[1] = 5i;
  __imag__ next(sp)->z = 8;
  ASSERT(3, calls); ASSERT_C(2, 8, s.z); ASSERT_C(0, 5, s.f[1]);
  struct in t = s;
  t.z = t.f[0] = s.z + 1;
  ASSERT_C(3, 8, t.z); ASSERT_C(3, 8, t.f[0]); ASSERT_C(2, 8, s.z);
  dc a[2][2] = {{1, 2i}, {3}};
  ASSERT_C(0, 2, a[0][1]); ASSERT_C(3, 0, a[1][0]); ASSERT_C(0, 0, a[1][1]);
  a[1][1] = a[0][0] + a[0][1] * a[1][0]; ASSERT_C(1, 6, a[1][1]);
  ASSERT_C(4, 5, *&(dc){C(4, 5)}); ASSERT_C(4, 0, (dc){4}); ASSERT_C(3, 0, ((struct in){.z = 3}).z);
  calls = 0;
  ASSERT_DBL(1, __real__ count()); ASSERT_DBL(-2, __imag__ count()); ASSERT_C(4, -3, count() + 1);
  ASSERT_DBL(4, __real__ C(4, count())); ASSERT(4, calls);
  ASSERT_C(1, 2, ({ dc x = C(1, 1); x + 1i; })); ASSERT_C(5, 0, (z = 5, z));
  volatile dc v = C(1, 2); dc w = v; v = v * 2; __real__ v += 1;
  ASSERT_C(1, 2, w); ASSERT_C(3, 4, v);
  const dc k = 2i; ASSERT_C(-4, 0, k * k);
  __auto_type x = k + 1; ASSERT_C(1, 2, x);
  __typeof__(__real__ x) y = 2.5; ASSERT_DBL(2.5, y);
  dc big = 0; for (int j = 0; j < 100; j++) big += a[j & 1][j >> 1 & 1]; ASSERT_C(125, 200, big);
}

static dc sum(int n, ...) {
  va_list ap;
  dc s = 0;
  va_start(ap, n);
  while (n--) {
    s += va_arg(ap, dc);
    s += va_arg(ap, fc);
    s += va_arg(ap, int);
    s += (dc)va_arg(ap, lc);
  }
  va_end(ap);
  return s;
}
static dc old_style(a, f, n) fc a; float f; dc n; { return a * f + n; }

static void calls_test(void) {
  dc a = C(1, 2); fc f = a; lc l = a;
  ASSERT_C(20, 24, sum(4, a, f, 2, l, a, f, 2, l, a, f, 2, l, a, f, 2, l));
  ASSERT_C(3, 7, old_style(f, 2.0f, C(1, 3)));
  dc (*fn)(dc, dc) = mul;
  ASSERT_C(-3, 4, fn(a, a)); ASSERT_C(-3, 4, mul(a, f)); ASSERT_C(2, 0, mul(2, 1));
  double creal(dc), cimag(dc); dc conj(dc); float crealf(fc); long double cimagl(lc);
  ASSERT_DBL(1, creal(a)); ASSERT_DBL(2, cimag(a)); ASSERT_C(1, -2, conj(a));
  ASSERT_DBL(1, crealf(a)); ASSERT_TRUE(cimagl(a) == 2 && creal(3) == 3);
  ASSERT_DBL(1, __builtin_creal(a)); ASSERT_DBL(2, __builtin_cimagf(a)); ASSERT_C(1, -2, __builtin_conjl(a));
}

/* GNU C: complex integers, without division */
static void integers(void) {
  int _Complex a = 3 + 4i, b = 2i;
  _Static_assert(SAME(int _Complex, 1i) && SAME(unsigned long _Complex, 1uli), "types");
  a = a * b - 1; ASSERT(-9, __real__ a); ASSERT(6, __imag__ a);
  ASSERT_C(-9, 6, a); ASSERT_C(-4.5, 3, a * 0.5);
  a = C(2.9, -3.9); ASSERT(2, __real__ a); ASSERT(-3, __imag__ a); ASSERT_TRUE(a == 2 - 3i && a != 2);
  unsigned char _Complex c = 255 + 1i; c += 1; ASSERT(0, __real__ c); ASSERT(1, __imag__ c);
}

static void limited_range(void) {
  dc i = C(INF, INF), a = C(1, 1);
  {
#pragma STDC CX_LIMITED_RANGE ON
    ASSERT_C(NAN, INF, i * a);
    ASSERT_C(0.5, 0.5, C(0, 1) / a);
  }
  ASSERT_TRUE(is_inf(i * a) && __imag__ (i * a) == INF);
  dc n = C(INF, NAN) * a;
  ASSERT_TRUE(is_inf(n));
}

int main(void) {
  constants();
  arithmetic();
  comparisons();
  objects();
  calls_test();
  integers();
  limited_range();
  printf("OK\n");
  return 0;
}
