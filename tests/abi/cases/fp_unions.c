// Unions of floating members are homogeneous aggregates on aarch64: as many
// members as the largest one has.
#include "../common.h"
typedef union { double a, b; } U1;
typedef union { float a; float v[3]; struct { float x, y; } p; } U2;
typedef struct { U1 u; double d; } S1;
typedef union { float f; double d; } U3;       // of two types: none
#define TYPES(X) X(U1) X(U2) X(S1) X(U3)
#ifdef ABI_CALLEE
#define DEF(T) T f_##T(double a, T v, float b, T w, int i) { \
  show_bytes(#T, &v, sizeof v); show_bytes(#T, &w, sizeof w); printf("%g %g %d\n", a, b, i); return w; }
#else
#define DEF(T) T f_##T(double, T, float, T, int); \
  static void run_##T(void) { T v, w, r; fill(&v, sizeof v, 5); fill(&w, sizeof w, 9); \
    r = f_##T(1.5, v, 2.5f, w, 3); show_bytes(#T " ret", &r, sizeof r); }
#endif
TYPES(DEF)
#ifndef ABI_CALLEE
int main(void) {
#define RUN(T) run_##T();
  TYPES(RUN)
  return 0;
}
#endif
