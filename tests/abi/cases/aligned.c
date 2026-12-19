// Over-aligned composites. The argument alignment of a composite is the
// largest alignment of its members, not the attribute on the composite itself
// (GCC's behaviour). A member declared with aligned(16) does raise it.
#include "../common.h"

typedef struct { long x, y; } __attribute__((aligned(16))) A16;   // align 8 for args
typedef struct { long x, y; } NA;                                  // align 8
typedef struct { unsigned char c[16]; } __attribute__((aligned(16))) A16c;  // align 1
typedef struct { unsigned char c[32]; } __attribute__((aligned(32))) A32c;  // align 1
typedef struct { long a __attribute__((aligned(16))); long b; } MEM16;     // align 16
typedef struct { A16 a, b; } NEST16;     // member align 16, size 32


#ifdef ABI_CALLEE
#define DEF(T)                                                                \
  T af_##T(int a, T v, int b, T w, int c) {                                   \
    printf(#T " af %d %d %d\n", a, b, c);                                     \
    show_bytes(#T " af v", &v, sizeof v);                                     \
    show_bytes(#T " af w", &w, sizeof w);                                     \
    xor_bytes(&v, &w, sizeof v);                                              \
    return v;                                                                 \
  }                                                                           \
  T ag_##T(long x0, long x1, long x2, long x3, long x4, long x5, long x6,     \
           T v, int z) {                                                      \
    printf(#T " ag %ld %ld %ld %ld %ld %ld %ld z=%d\n", x0, x1, x2, x3, x4,   \
           x5, x6, z);                                                        \
    show_bytes(#T " ag v", &v, sizeof v);                                     \
    return v;                                                                 \
  }                                                                           \
  T ah_##T(long x0, long x1, long x2, long x3, long x4, long x5, T v, int z, \
           T w) {                                                             \
    printf(#T " ah %ld %ld %ld %ld %ld %ld z=%d\n", x0, x1, x2, x3, x4, x5, z); \
    show_bytes(#T " ah v", &v, sizeof v);                                     \
    show_bytes(#T " ah w", &w, sizeof w);                                     \
    return w;                                                                 \
  }
#else
#define DEF(T)                                                                \
  T af_##T(int, T, int, T, int);                                              \
  T ag_##T(long, long, long, long, long, long, long, T, int);                \
  T ah_##T(long, long, long, long, long, long, T, int, T);                    \
  static void run_##T(void) {                                                 \
    T v, w, r;                                                                \
    fill(&v, sizeof v, 41);                                                   \
    fill(&w, sizeof w, 43);                                                   \
    r = af_##T(1, v, 2, w, 3);                                                \
    show_bytes(#T " ret af", &r, sizeof r);                                   \
    r = ag_##T(1, 2, 3, 4, 5, 6, 7, w, 8);                                    \
    show_bytes(#T " ret ag", &r, sizeof r);                                   \
    r = ah_##T(1, 2, 3, 4, 5, 6, v, 7, w);                                    \
    show_bytes(#T " ret ah", &r, sizeof r);                                   \
  }
#endif

DEF(A16) DEF(NA) DEF(A16c) DEF(A32c) DEF(MEM16) DEF(NEST16)

#ifndef ABI_CALLEE
int main(void) {
  run_A16(); run_NA(); run_A16c(); run_A32c(); run_MEM16(); run_NEST16();
  return 0;
}
#endif
