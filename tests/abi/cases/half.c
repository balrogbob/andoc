// _Float16 and, on arm64, __fp16: alone, in structures and unions (homogeneous
// or not), in registers and on the stack, after ... and returned.
#include <stdarg.h>
#include "../common.h"

typedef _Float16 H;
typedef struct { H a; } H1;
typedef struct { H a, b; } H2;
typedef struct { H a, b, c; } H3;
typedef struct { H a[4]; } H4;
typedef struct { H a[5]; } H5;              // not an HFA
typedef struct { H2 p; H q; } HNest;
typedef struct { H a; float f; } HF;        // no HFA either
typedef struct { H a, b; float f; } HHF;
typedef struct { H a; double d; } HD;
typedef struct { H a; short s; } HS;
typedef struct { H a; H b; int i; H c; } HI;
typedef struct { char c; H a; } CH;
typedef union { H a; H b[3]; } HU;
typedef struct { H a[9]; } H9;
#ifdef __aarch64__
typedef struct { __fp16 a, b; } P2;
#define MORE(X) X(P2)
#else
#define MORE(X)
#endif
#define ALL(X) X(H1) X(H2) X(H3) X(H4) X(H5) X(HNest) X(HF) X(HHF) X(HD) X(HS) X(HI) X(CH) X(HU) X(H9) MORE(X)

#ifdef ABI_CALLEE
#define DEF(T)                                                          \
  T r_##T(int i, T v, H d, T w) {                                       \
    show_bytes(#T " v", &v, sizeof v); show_bytes(#T " w", &w, sizeof w); \
    printf("%d %g\n", i, (double)d);                                    \
    xor_bytes(&v, &w, sizeof v);                                        \
    return v;                                                           \
  }                                                                     \
  T s_##T(H a0, H a1, H a2, H a3, H a4, H a5, H a6, T v, H last, T w) { \
    printf("%g %g %g %g %g %g %g %g\n", (double)a0, (double)a1, (double)a2, (double)a3, (double)a4, (double)a5, (double)a6, (double)last); \
    show_bytes(#T " sv", &v, sizeof v); show_bytes(#T " sw", &w, sizeof w); \
    return w;                                                           \
  }
ALL(DEF)
H many(H a, float b, H c, double d, H e, H f, H g, H h, H i, int j, H k) {
  printf("%g %g %g %g %g %g %g %g %g %d %g\n", (double)a, b, (double)c, d, (double)e, (double)f, (double)g, (double)h, (double)i, j, (double)k);
  return k;
}
H kept(H a, H *p) { *p = a; return -a; }
void vars(int n, ...) {
  va_list ap;
  va_start(ap, n);
  for (int i = 0; i < n; i++) {
    printf("%g ", (double)va_arg(ap, H));
    printf("%d ", va_arg(ap, int));
    H3 h = va_arg(ap, H3);
    show_bytes("H3", &h, sizeof h);
  }
  va_end(ap);
}
#ifdef __aarch64__
__fp16 fp(__fp16 a, __fp16 b) { printf("%g %g\n", a, b); return b; }
#endif
#else
#define DECL(T) T r_##T(int, T, H, T); T s_##T(H, H, H, H, H, H, H, T, H, T);
ALL(DECL)
H many(H a, float b, H c, double d, H e, H f, H g, H h, H i, int j, H k);
H kept(H a, H *p);
void vars(int n, ...);
#ifdef __aarch64__
__fp16 fp(__fp16 a, __fp16 b);
#endif
int main(void) {
  // (padding is not copied by everybody: only the members are filled)
#define CALL(T) {                                                       \
    T v, w, r;                                                          \
    fill(&v, sizeof v, 0); xor_bytes(&v, &v, sizeof v); w = v;          \
    int n = sizeof(T) / 2 < 3 ? sizeof(T) / 2 : 3;                      \
    if (__builtin_types_compatible_p(T, HF) || __builtin_types_compatible_p(T, HD) || __builtin_types_compatible_p(T, CH)) n = 0; \
    fill(&v, n * 2, 5); fill(&w, n * 2, 9); *(char *)&v = 7; *(char *)&w = 9; \
    r = r_##T(7, v, 2.5, w); show_bytes("ret", &r, sizeof r);           \
    r = s_##T(1, 2, 3, 4, 5, 6, 7, v, 8.5, w); show_bytes("ret", &r, sizeof r); }
  ALL(CALL)
  printf("%g\n", (double)many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11));
  H x = 5, y;
  printf("%g", (double)kept(x, &y));
  printf(" %g\n", (double)y);
  vars(3, (H)1, 2, (H3){1, 2, 3}, (H)4, 5, (H3){4, 5, 6}, (H)7, 8, (H3){7, 8, 9});
  vars(5, (H)1, 2, (H3){1, 2, 3}, (H)4, 5, (H3){4, 5, 6}, (H)7, 8, (H3){7, 8, 9}, (H)1, 2, (H3){1, 2, 3}, (H)4, 5, (H3){4, 5, 6});
#ifdef __aarch64__
  printf("%g\n", fp(1, 2));
  printf("%g\n", fp(x, y + 1));
#endif
  return 0;
}
#endif
