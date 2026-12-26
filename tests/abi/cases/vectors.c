// Vectors of 8 and 16 bytes, alone and in aggregates: in registers, partly in
// registers, on the stack, as results and as variable arguments.
#ifndef WIN_ABI_COMMON_H   // tests/win/abi/vectors.c includes this file
#include "../common.h"
#include <stdarg.h>
#endif

typedef int V4 __attribute__((vector_size(16)));
typedef double VD __attribute__((vector_size(16)));
typedef unsigned char VB __attribute__((vector_size(8)));
typedef float V2 __attribute__((vector_size(8)));
typedef struct { V4 a; } S1;
typedef struct { V4 a, b; } S2;
typedef struct { V4 v[3]; } S3;
typedef struct { V4 a; VD b; V4 c, d; } S4;     // a homogeneous aggregate of vectors
typedef struct { VB a, b; } H2;
typedef struct { VB v[4]; } H4;
typedef struct { VB a; double d; } M1;
typedef struct { VB a; int i, j; } M2;
typedef struct { V4 a, l; double d[2]; } M3;
typedef struct { V4 a; VB b, c; } M4;
typedef struct { V4 v[5]; } Big;
typedef union { V4 v; double d[2]; } U1;
typedef union { V4 v; int i[4]; } U2;
typedef union { V4 v; VD w; } U3;
typedef struct { VB a; } H1;

#define TYPES(X) X(V4) X(VD) X(VB) X(V2) X(S1) X(S2) X(S3) X(S4) X(H1) X(H2) X(H4) X(M1) X(M2) X(M3) X(M4) \
  X(Big) X(U1) X(U2) X(U3)

#ifdef ABI_CALLEE
#define DEF(T)                                                                \
  T few_##T(int i, T v, double d, T w, float f, long l) {                     \
    show_bytes(#T " v", &v, sizeof v);                                        \
    show_bytes(#T " w", &w, sizeof w);                                        \
    printf(#T " i=%d d=%g f=%g l=%ld\n", i, d, f, l);                         \
    xor_bytes(&v, &w, sizeof v);                                              \
    return v;                                                                 \
  }                                                                           \
  T most_##T(double a0, double a1, double a2, double a3, double a4, double a5, V4 a6, T v, double b, int x, T w, \
             int y) {                                                         \
    printf(#T " %g %g %g %g %g %g %g x=%d y=%d\n", a0, a1, a2, a3, a4, a5, b, x, y); \
    show_bytes("a6", &a6, sizeof a6);                                         \
    show_bytes(#T " v", &v, sizeof v);                                        \
    show_bytes(#T " w", &w, sizeof w);                                        \
    return w;                                                                 \
  }                                                                           \
  void var_##T(int n, ...) {                                                  \
    va_list ap;                                                               \
    va_start(ap, n);                                                          \
    for (int i = 0; i < n; i++) {                                             \
      int k = va_arg(ap, int);                                                \
      T v = va_arg(ap, T);                                                    \
      double d = va_arg(ap, double);                                          \
      printf(#T " var %d %g\n", k, d);                                        \
      show_bytes(#T " var", &v, sizeof v);                                    \
    }                                                                         \
    va_end(ap);                                                               \
  }
#else
#define DEF(T)                                                                \
  T few_##T(int, T, double, T, float, long);                                  \
  T most_##T(double, double, double, double, double, double, V4, T, double, int, T, int); \
  void var_##T(int, ...);                                                     \
  static void run_##T(void) {                                                 \
    T v, w, r;                                                                \
    V4 q = {1, -2, 3, -4};                                                    \
    fill(&v, sizeof v, 5);                                                    \
    fill(&w, sizeof w, 9);                                                    \
    r = few_##T(7, v, 2.5, w, 1.25f, 99);                                     \
    show_bytes(#T " few", &r, sizeof r);                                      \
    T (*volatile p)(double, double, double, double, double, double, V4, T, double, int, T, int) = most_##T; \
    r = p(1, 2, 3, 4, 5, 6, q, v, 8.5, 42, w, 43);                            \
    show_bytes(#T " most", &r, sizeof r);                                     \
    var_##T(6, 1, v, 1.5, 2, w, 2.5, 3, v, 3.5, 4, w, 4.5, 5, v, 5.5, 6, w, 6.5); \
  }
#endif

TYPES(DEF)

#ifndef ABI_CALLEE
int main(void) {
#define RUN(T) run_##T();
  TYPES(RUN)
  return 0;
}
#endif
