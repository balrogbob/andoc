// Over-aligned composites. This case runs on x86_64 and aarch64, and the two
// architectures use different argument rules.
//
// x86_64-specific (System V, as GCC implements it): a composite's argument
// alignment is its type alignment with any aligned() attribute included
// (GCC 4.6 and later), so aligned(32) gives 32. A stack-passed argument starts
// at an offset that is a multiple of that alignment, measured from the start
// of the stack argument area. The caller realigns rsp for such calls. The
// va_arg overflow pointer is aligned to the type's alignment, and a
// register-returned over-aligned value goes through ret_buffer.
//
// AAPCS64 (aarch64) differs: a composite's alignment is the largest alignment
// of its members, and an aligned() attribute on the composite itself does not
// raise it. The stack argument alignment is then capped at 8 or 16: a
// composite whose member alignment is 16 or more is placed on a 16-byte
// boundary, anything else on an 8-byte boundary. Natural alignment is used up
// to 16, never 32 (see arg_align and classify_arg in src/codegen_arm64.c).
//
// The table gives the stack-argument alignment for each case. The x86_64
// column is gcc's; the aarch64 column is what src/codegen_arm64.c computes, and
// gcc agrees with it (tests/abi/run.sh passes on both architectures).
//
//   type    attribute   x86_64 stack alignment (gcc)   aarch64 stack alignment
//   A16     16          16                             8   (members are long)
//   NA      none        8                              8
//   A16c    16          16                             8   (members are char)
//   A32c    32          32                             8   (members are char)
//   MEM16   member 16   16                             16  (member align 16)
//   NEST16  member 16   16                             16  (member align 16)
#include <stdarg.h>
#include "../common.h"

typedef struct { long x, y; } __attribute__((aligned(16))) A16;   // stack align 16
typedef struct { long x, y; } NA;                                  // stack align 8
typedef struct { unsigned char c[16]; } __attribute__((aligned(16))) A16c;  // stack align 16
typedef struct { unsigned char c[32]; } __attribute__((aligned(32))) A32c;  // stack align 32
typedef struct { long a __attribute__((aligned(16))); long b; } MEM16;     // stack align 16
typedef struct { A16 a, b; } NEST16;     // member align 16, size 32
// Over-aligned but register-passed: INTEGER class (L32) and SSE class (D32).
typedef struct { long a; } __attribute__((aligned(32))) L32;
typedef struct { double d; } __attribute__((aligned(32))) D32;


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

DEF(A16) DEF(NA) DEF(A16c) DEF(A32c) DEF(MEM16) DEF(NEST16) DEF(L32) DEF(D32)

// Variadic: a 32-aligned MEMORY struct and a 32-aligned register struct are
// read with va_arg. Overflow-area alignment is the diagnostic here.
#ifdef ABI_CALLEE
long vaa(int n, ...) {
  va_list ap;
  A32c p;
  A16 q;
  D32 d;
  L32 l;
  va_start(ap, n);
  p = va_arg(ap, A32c);
  show_bytes("vaa A32c", &p, sizeof p);
  q = va_arg(ap, A16);
  show_bytes("vaa A16", &q, sizeof q);
  printf("vaa z %ld n %d\n", va_arg(ap, long), n);
  d = va_arg(ap, D32);
  show_bytes("vaa D32", &d, sizeof d);
  l = va_arg(ap, L32);
  show_bytes("vaa L32", &l, sizeof l);
  va_end(ap);
  return n;
}
#else
long vaa(int, ...);
static void run_va(void) {
  A32c p;
  A16 q;
  D32 d;
  L32 l;
  fill(&p, sizeof p, 51);
  fill(&q, sizeof q, 52);
  fill(&d, sizeof d, 53);
  fill(&l, sizeof l, 54);
  printf("vaa ret %ld\n", vaa(5, p, q, 99L, d, l));
}
#endif

#ifndef ABI_CALLEE
int main(void) {
  run_A16(); run_NA(); run_A16c(); run_A32c(); run_MEM16(); run_NEST16();
  run_L32(); run_D32();
  run_va();
  return 0;
}
#endif
