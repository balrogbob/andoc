// Loop nests over a[i][j]: matrix products of constant and other sizes, also
// into a matrix that is one of the factors.
#include "test.h"
#define NI __attribute__((noinline))
#define TYPES(T, n)                                                                    \
  typedef struct { T a[4][4]; } n##4;                                                  \
  typedef struct { T a[5][6]; } n##5;                                                  \
  NI static n##4 n##mul4(const n##4 *x, const n##4 *y) {                               \
    n##4 m;                                                                            \
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {                          \
      T s = 0; for (int k = 0; k < 4; k++) s += x->a[i][k] * y->a[k][j]; m.a[i][j] = s; } \
    return m;                                                                          \
  }                                                                                    \
  NI static void n##into(const n##4 *x, const n##4 *y, n##4 *m) {                      \
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {                          \
      T s = 0; for (int k = 0; k < 4; k++) s += x->a[i][k] * y->a[k][j]; m->a[i][j] = s; } \
  }                                                                                    \
  NI static void n##any(int r, int c, int l, T x[][9], T y[][9], T m[][9]) {           \
    for (int i = 0; i < r; i++) for (int j = 0; j < c; j++) {                          \
      T s = 1; for (int k = 0; k < l; k++) s += x[i][k] * y[k][j]; m[i][j] = s; }      \
  }                                                                                    \
  NI static T n##local(int p, int q, int R) {                                                 \
    T x[4][4], y[4][4], z[4][4], w[6][5], t = 0;                                       \
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) x[i][j] = i * p + j, y[i][j] = i - j * q; \
    for (int r = 0; r < R; r++) {                                                      \
      for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {                        \
        T s = 0; for (int k = 0; k < 4; k++) s += x[i][k] * y[k][j]; z[i][j] = s; }    \
      for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) x[i][j] = z[i][j] - r;   \
    }                                                                                  \
    for (int i = 0; i < 6; i++) for (int j = 0; j < 5; j++) {                          \
      T s = 0; for (int k = 0; k < 4; k++) s += x[k][k] * j - k; w[i][j] = s + i; }    \
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) t += x[i][j] * (i + 1) - w[i + 2][j + 1] * j; \
    return t;                                                                          \
  }                                                                                    \
  static int n##test(void) {                                                           \
    int bad = 0;                                                                       \
    n##4 x, y, m;                                                                      \
    for (int i = 0; i < 16; i++) x.a[i / 4][i % 4] = i, y.a[i / 4][i % 4] = 20 - 3 * i; \
    m = n##mul4(&x, &y);                                                               \
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {                          \
      volatile T s = 0; for (int k = 0; k < 4; k++) s += x.a[i][k] * y.a[k][j];        \
      bad += m.a[i][j] != s; }                                                         \
    /* Every result is read again by the next. */                                      \
    n##4 v = x;                                                                        \
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {                          \
      volatile T s = 0; for (int k = 0; k < 4; k++) s += v.a[i][k] * y.a[k][j];        \
      v.a[i][j] = s; }                                                                 \
    n##into(&x, &y, &x);                                                               \
    for (int i = 0; i < 16; i++) bad += x.a[i / 4][i % 4] != v.a[i / 4][i % 4];        \
    for (int r = 0; r < 4; r++) for (int c = 0; c < 9; c++) for (int l = 0; l < 4; l++) { \
      T a[9][9], b[9][9], q[9][9];                                                     \
      for (int i = 0; i < 81; i++) a[i / 9][i % 9] = i, b[i / 9][i % 9] = 40 - i, q[i / 9][i % 9] = -1; \
      n##any(r, c, l, a, b, q);                                                        \
      for (int i = 0; i < 9; i++) for (int j = 0; j < 9; j++) {                        \
        volatile T s = i < r && j < c ? 1 : -1;                                        \
        for (int k = 0; k < l && i < r && j < c; k++) s += a[i][k] * b[k][j];          \
        bad += q[i][j] != s; }                                                         \
    }                                                                                  \
    return bad;                                                                        \
  }
TYPES(double, d)
TYPES(float, f)
TYPES(int, i)
int main(void) {
  ASSERT(0, dtest());
  ASSERT(0, ftest());
  ASSERT(0, itest());
  ASSERT(1, dlocal(2, 3, 3) == 1037420);
  ASSERT(1, flocal(1, 2, 1) == (float)6780);
  ASSERT(22900, ilocal(2, 3, 1));
  printf("OK\n");
  return 0;
}
