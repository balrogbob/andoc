// arch: aarch64
// long double (binary128) scalars, and composites of long double: HFAs of 1-4
// members (passed in q registers, returned in q0..q3), arrayed and nested
// forms, and non-HFAs (5 members, or mixed with double) that go by reference.
#include "../common.h"

typedef struct { long double a; } LD1;
typedef struct { long double a, b; } LD2;
typedef struct { long double a[3]; } LD3;
typedef struct { long double a, b, c, d; } LD4;
typedef struct { LD2 p, q; } LDNest;        // 4 long doubles, nested
typedef struct { long double a[5]; } LD5;   // not an HFA, 80 bytes
typedef struct { long double a; double b; } LDMix;  // not an HFA, 32 bytes
typedef struct { long double a; } LDA;   // scalar-like long double, align 16

#ifdef ABI_CALLEE
long double lsf(int i, long double a, double d, long double b, float f,
                long double c, int j, long double e, long double g,
                long double h, long double k, long double m, long double n,
                long double p, long double q) {
  show_bytes("lsf a", &a, sizeof a);
  show_bytes("lsf b", &b, sizeof b);
  show_bytes("lsf c", &c, sizeof c);
  show_bytes("lsf e", &e, sizeof e);
  show_bytes("lsf q", &q, sizeof q);
  printf("lsf i=%d d=%.17g f=%.9g j=%d\n", i, d, f, j);
  show_bytes("lsf h", &h, sizeof h);
  show_bytes("lsf k", &k, sizeof k);
  show_bytes("lsf m", &m, sizeof m);
  show_bytes("lsf n", &n, sizeof n);
  show_bytes("lsf p", &p, sizeof p);
  show_bytes("lsf g", &g, sizeof g);
  return b;
}
#define DEF(T)                                                                \
  T hf_##T(int i, T v, double d, T w, float f) {                              \
    show_bytes(#T " hf v", &v, sizeof v);                                     \
    show_bytes(#T " hf w", &w, sizeof w);                                     \
    printf(#T " hf i=%d d=%.17g f=%.9g\n", i, d, f);                           \
    xor_bytes(&v, &w, sizeof v);                                              \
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
long double lsf(int, long double, double, long double, float, long double, int,
                long double, long double, long double, long double,
                long double, long double, long double, long double);
#define DEF(T)                                                                \
  T hf_##T(int, T, double, T, float);                                         \
  T hs_##T(double, double, double, double, double, double, double, double, T, \
           double, int);                                                      \
  static void run_##T(void) {                                                 \
    T v, w, r;                                                                \
    fill(&v, sizeof v, 11);                                                   \
    fill(&w, sizeof w, 13);                                                   \
    r = hf_##T(7, v, 2.5, w, 1.25f);                                          \
    show_bytes(#T " ret hf", &r, sizeof r);                                   \
    show_bytes(#T " v", &v, sizeof v);                                        \
    r = hs_##T(1, 2, 3, 4, 5, 6, 7, 8, v, 9.5, 43);                           \
    show_bytes(#T " ret hs", &r, sizeof r);                                   \
  }
#endif

DEF(LD1) DEF(LD2) DEF(LD3) DEF(LD4) DEF(LDNest) DEF(LD5) DEF(LDMix) DEF(LDA)

#ifdef ABI_CALLEE
#else
static void run_scalar(void) {
  long double a, b, c, e, g, h, k, m, n, p, q;
  fill(&a, 16, 21); fill(&b, 16, 22); fill(&c, 16, 23); fill(&e, 16, 24);
  fill(&g, 16, 25); fill(&h, 16, 26); fill(&k, 16, 27); fill(&m, 16, 28);
  fill(&n, 16, 29); fill(&p, 16, 30); fill(&q, 16, 31);
  long double r = lsf(3, a, 0.75, b, 2.5f, c, 4, e, g, h, k, m, n, p, q);
  show_bytes("ret lsf", &r, sizeof r);
}
#endif

#ifndef ABI_CALLEE
int main(void) {
  run_LD1(); run_LD2(); run_LD3(); run_LD4(); run_LDNest(); run_LD5();
  run_LDMix(); run_LDA(); run_scalar();
  return 0;
}
#endif
