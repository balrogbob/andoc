// Floating point composites: float and double homogeneous aggregates (1-4
// members, nested and arrayed), and look-alikes that are not HFAs. Each type
// is passed in registers, partly in registers (7 doubles already used), and
// on the stack (8 doubles already used), and returned.
#include "../common.h"

typedef struct { float a; } F1;
typedef struct { float a, b; } F2;
typedef struct { float a, b, c; } F3;
typedef struct { float a, b, c, d; } F4;
typedef struct { double a; } D1;
typedef struct { double a, b; } D2;
typedef struct { double a, b, c; } D3;
typedef struct { double a, b, c, d; } D4;
typedef struct { D2 p, q; } DNest;          // 4 doubles, nested
typedef struct { float v[4]; } FArr;        // 4 floats, arrayed
typedef struct { struct { float x, y; } p; float z; } FNest;  // 3 floats
typedef struct { D2 a[2]; } D2x2;           // 4 doubles, array of structs
typedef struct { float f, g; double d; } Mix2;   // not an HFA, 16 bytes
typedef struct { float a[3]; unsigned int c; } FC;  // not an HFA, 16 bytes
typedef struct { double a[5]; } D5;         // not an HFA, 40 bytes

#ifdef ABI_CALLEE
#define DEF(T)                                                                \
  T hf_##T(int i, T v, double d, T w, float f) {                              \
    show_bytes(#T " hf v", &v, sizeof v);                                     \
    show_bytes(#T " hf w", &w, sizeof w);                                     \
    printf(#T " hf i=%d d=%.17g f=%.9g\n", i, d, f);                           \
    xor_bytes(&v, &w, sizeof v);                                              \
    return v;                                                                 \
  }                                                                           \
  T hp_##T(double a0, double a1, double a2, double a3, double a4, double a5,  \
           double a6, T v, double last, int x) {                              \
    printf(#T " hp %.17g %.17g %.17g %.17g %.17g %.17g %.17g last=%.17g x=%d\n", \
           a0, a1, a2, a3, a4, a5, a6, last, x);                              \
    show_bytes(#T " hp v", &v, sizeof v);                                     \
    return v;                                                                 \
  }                                                                           \
  T hs_##T(double a0, double a1, double a2, double a3, double a4, double a5,  \
           double a6, double a7, T v, double last, int x) {                   \
    printf(#T " hs %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g last=%.17g x=%d\n", \
           a0, a1, a2, a3, a4, a5, a6, a7, last, x);                          \
    show_bytes(#T " hs v", &v, sizeof v);                                     \
    return v;                                                                 \
  }
#else
#define DEF(T)                                                                \
  T hf_##T(int, T, double, T, float);                                         \
  T hp_##T(double, double, double, double, double, double, double, T, double, \
           int);                                                              \
  T hs_##T(double, double, double, double, double, double, double, double, T, \
           double, int);                                                      \
  static void run_##T(void) {                                                 \
    T v, w, r;                                                                \
    fill(&v, sizeof v, 5);                                                    \
    fill(&w, sizeof w, 9);                                                    \
    r = hf_##T(7, v, 2.5, w, 1.25f);                                          \
    show_bytes(#T " ret hf", &r, sizeof r);                                   \
    show_bytes(#T " v", &v, sizeof v);                                        \
    r = hp_##T(1, 2, 3, 4, 5, 6, 7, w, 8.5, 42);                              \
    show_bytes(#T " ret hp", &r, sizeof r);                                   \
    r = hs_##T(1, 2, 3, 4, 5, 6, 7, 8, v, 9.5, 43);                           \
    show_bytes(#T " ret hs", &r, sizeof r);                                   \
  }
#endif

DEF(F1) DEF(F2) DEF(F3) DEF(F4) DEF(D1) DEF(D2) DEF(D3) DEF(D4)
DEF(DNest) DEF(FArr) DEF(FNest) DEF(D2x2) DEF(Mix2) DEF(FC) DEF(D5)

#ifndef ABI_CALLEE
int main(void) {
  run_F1(); run_F2(); run_F3(); run_F4(); run_D1(); run_D2(); run_D3();
  run_D4(); run_DNest(); run_FArr(); run_FNest(); run_D2x2(); run_Mix2();
  run_FC(); run_D5();
  return 0;
}
#endif
