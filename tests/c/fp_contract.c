// a * b + c may be rounded once or twice (-ffp-contract), but nothing else. The operands
// here give 0 with two roundings, and +-E with one. tests/driver tests when it is which.
#include "test.h"

#define NOINLINE __attribute__((noinline))
#define TYPES(X) X(float, f, 0x1p-13f, 0x1p-26f) X(double, d, 0x1p-27, 0x1p-54)
typedef float vf __attribute__((vector_size(16)));
typedef double vd __attribute__((vector_size(16)));

#define FUNCTIONS(T, n) \
  NOINLINE T n##_ma(T a, T b, T c) { return a * b + c; } \
  NOINLINE T n##_am(T a, T b, T c) { return c + b * a; } \
  NOINLINE T n##_ms(T a, T b, T c) { return a * b - c; } \
  NOINLINE T n##_nma(T a, T b, T c) { return c - a * b; } \
  NOINLINE T n##_neg(T a, T b, T c) { return -(a * b) + c; } \
  NOINLINE T n##_nms(T a, T b, T c) { return -(a * b) - c; } \
  NOINLINE T n##_zero(T a, T b) { return a * b - b * a; } \
  NOINLINE T n##_two(T a, T b, T c, T *q) { T p = a * b; *q = p - c; return c - p; } \
  NOINLINE T n##_kept(T a, T b, T c, T *q) { T p = a * b; *q = p; return p - c; } \
  NOINLINE T n##_change(T a, T b, T c) { T p = a * b; a = a + b; return (p - c) * (a - b); } \
  NOINLINE T n##_same(T a, T b) { T p = a * b; return p + p; } \
  NOINLINE T n##_load(T a, T *b, T *c) { return a * *b - *c; } \
  NOINLINE T n##_load2(T a, T *b, T c) { return a * *b - c + a; } \
  NOINLINE T n##_diff(T a, T b, T c, T d) { return a * b - c * d; } \
  NOINLINE T n##_loop(T *a, T *b, T c, int k) { \
    T s = c; \
    for (int i = 0; i < k; i++) \
      s = s + a[i] * b[i]; \
    return s; \
  }
FUNCTIONS(float, f)
FUNCTIONS(double, d)
FUNCTIONS(vf, vf)
FUNCTIONS(vd, vd)

// Products that are subtracted from others and used again: arm64 negates each.
NOINLINE vf many(vf a, vf b, vf c, vf d) {
  vf q = a * b, q2 = b * b, q3 = a * a, p = c * d, p2 = c * c, p3 = d * d;
  vf x = q - p, x2 = q2 - p2, x3 = q3 - p3;
  return x + 100 * x2 + 10000 * x3 + (p + a) * (p2 + a) * (p3 + b);
}

// The first and the last lane; all are equal.
#define LANE(T, x) ({ __auto_type x_ = (x); T l_[sizeof x_ / sizeof(T)]; memcpy(l_, &x_, sizeof x_); \
                      ASSERT_TRUE(l_[0] == l_[sizeof x_ / sizeof(T) - 1]); (double)l_[0]; })
#define EITHER(e, T, x) ({ double r_ = LANE(T, x); ASSERT_TRUE(r_ == 0 || r_ == (e)); })

#define CHECK(V, n, T, h, e) { \
    volatile T vx = 1 + h, vc = 1 + 2 * h; \
    V a = (V){0} + (T)vx, c = (V){0} + (T)vc, q, zero = {0}; \
    V as[3] = {a, zero, a}, bs[3] = {a, a, a}; \
    EITHER(e, T, n##_ma(a, a, -c)); \
    EITHER(e, T, n##_am(a, a, -c)); \
    EITHER(e, T, n##_ms(a, a, c)); \
    EITHER(-e, T, n##_nma(a, a, c)); \
    EITHER(-e, T, n##_neg(a, a, c)); \
    EITHER(-e, T, n##_nms(a, a, -c)); \
    ASSERT_TRUE(LANE(T, n##_zero(a, a + a)) == 0); \
    EITHER(-e, T, n##_two(a, a, c, &q)); \
    EITHER(e, T, q); \
    EITHER(e, T, n##_kept(a, a, c, &q)); \
    ASSERT_TRUE(LANE(T, q) == vc); \
    EITHER(e * (1 + h), T, n##_change(a, a, c)); \
    ASSERT_TRUE(LANE(T, n##_same(a, a)) == 2 * vc); \
    EITHER(e, T, n##_load(a, &bs[1], &c)); \
    ASSERT_TRUE(LANE(T, n##_load2(a, &bs[0], c)) == vx); \
    EITHER(e, T, n##_diff(a, a, c, a / a)); \
    EITHER(-e, T, n##_diff(c, a / a, a, a)); \
    EITHER(e, T, n##_loop(as, bs, -c, 2)); \
  }

int main(void) {
  // (V){0} + x for a scalar type too
#define BOTH(T, n, h, e) CHECK(T, n, T, h, e) CHECK(v##n, v##n, T, h, e)
  TYPES(BOTH)
  vf z = {0};
  ASSERT_TRUE(LANE(float, many(z + 2, z + 3, z + 5, z + 7)) == (6 - 35) + 100 * (9 - 25) + 10000 * (4 - 49) + 37 * 27 * 52);
  printf("OK\n");
  return 0;
}
