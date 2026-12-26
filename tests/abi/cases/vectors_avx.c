// arch: x86_64
// flags: -mavx
// cpu: avx
// Vectors of 32 bytes with AVX, alone and in aggregates: in ymm registers, on the
// stack (always as variable arguments), as results.
#include "../common.h"
#include <stdarg.h>
#include <string.h>

typedef int Y8 __attribute__((vector_size(32)));
typedef double YD __attribute__((vector_size(32)));
typedef int V4 __attribute__((vector_size(16)));
typedef struct { Y8 a; } S1;
typedef struct { YD a[1]; } SA;
typedef struct { Y8 a, b; } S2;
typedef struct { Y8 a; int i; } M1;
typedef struct { V4 a, b; } H2;
typedef union { Y8 v; double d[4]; } U1;
typedef union { Y8 v; YD w; } U2;   // not as a variable argument: gcc 13 to 15 crash
typedef struct { double d[4]; } D4;
typedef struct { int i[8]; } __attribute__((aligned(32))) I8;
typedef struct { struct { YD v; } s; } N1;

#define TYPES(X) X(Y8) X(YD) X(S1) X(SA) X(S2) X(M1) X(H2) X(U1) X(D4) X(I8) X(N1) X(V4)

#ifdef ABI_CALLEE
#define DEF(T)                                                                \
  T few_##T(int i, T v, double d, T w, V4 f, long l) {                        \
    show_bytes(#T " v", &v, sizeof v);                                        \
    show_bytes(#T " w", &w, sizeof w);                                        \
    show_bytes(#T " f", &f, sizeof f);                                        \
    printf(#T " i=%d d=%g l=%ld\n", i, d, l);                                 \
    xor_bytes(&v, &w, sizeof v);                                              \
    return v;                                                                 \
  }                                                                           \
  T most_##T(double a0, double a1, double a2, double a3, double a4, double a5, Y8 a6, T v, double b, int x, T w, \
             int y, YD z) {                                                   \
    printf(#T " %g %g %g %g %g %g %g x=%d y=%d\n", a0, a1, a2, a3, a4, a5, b, x, y); \
    show_bytes("a6", &a6, sizeof a6);                                         \
    show_bytes(#T " v", &v, sizeof v);                                        \
    show_bytes(#T " w", &w, sizeof w);                                        \
    show_bytes("z", &z, sizeof z);                                            \
    return w;                                                                 \
  }                                                                           \
  void var_##T(int n, T first, ...) {                                         \
    va_list ap;                                                               \
    va_start(ap, first);                                                      \
    show_bytes(#T " first", &first, sizeof first);                            \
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
  T few_##T(int, T, double, T, V4, long);                                     \
  T most_##T(double, double, double, double, double, double, Y8, T, double, int, T, int, YD); \
  void var_##T(int, T, ...);                                                  \
  static void run_##T(void) {                                                 \
    T v, w, r;                                                                \
    Y8 q = {1, -2, 3, -4, 5, -6, 7, -8};                                      \
    YD z = {1.5, 2.5, -3.5, 4.5};                                             \
    memset(&v, 0, sizeof v);                                                  \
    memset(&w, 0, sizeof w);                                                  \
    fill(&v, sizeof(T) < 64 ? sizeof v : 36, 5);                              \
    fill(&w, sizeof(T) < 64 ? sizeof w : 36, 9);                              \
    r = few_##T(7, v, 2.5, w, (V4){9, 8, 7}, 99);                             \
    show_bytes(#T " few", &r, sizeof(T) < 64 ? sizeof r : 36);                \
    T (*volatile p)(double, double, double, double, double, double, Y8, T, double, int, T, int, YD) = most_##T; \
    r = p(1, 2, 3, 4, 5, 6, q, v, 8.5, 42, w, 43, z);                         \
    show_bytes(#T " most", &r, sizeof(T) < 64 ? sizeof r : 36);               \
    var_##T(6, w, 1, v, 1.5, 2, w, 2.5, 3, v, 3.5, 4, w, 4.5, 5, v, 5.5, 6, w, 6.5); \
  }
#endif

TYPES(DEF)

#ifdef ABI_CALLEE
U2 both(U2 a, S1 b, U2 c) {
  xor_bytes(&a, &b, sizeof a);
  xor_bytes(&a, &c, sizeof a);
  return a;
}
#else
U2 both(U2, S1, U2);
#endif

#ifndef ABI_CALLEE
int main(void) {
#define RUN(T) run_##T();
  TYPES(RUN)
  U2 a, c;
  S1 b;
  fill(&a, sizeof a, 1);
  fill(&b, sizeof b, 2);
  fill(&c, sizeof c, 3);
  a = both(a, b, c);
  show_bytes("both", &a, sizeof a);
  return 0;
}
#endif
