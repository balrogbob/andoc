// requires: _BitInt
// gcc-opt: -O2
// _BitInt(N) in memory, as arguments, results, structure members and variable
// arguments. The unused high bits are unspecified in both ABIs, so values are
// printed through shifts, never as bytes, and the callers pass sums, whose
// high bits a compiler may leave dirty.
#include <stdarg.h>
#include <stddef.h>
#include "../common.h"

#define TYPES(X)                                                               \
  X(s2, signed, 2) X(u1, unsigned, 1) X(s7, signed, 7) X(u8, unsigned, 8)      \
  X(s13, signed, 13) X(u17, unsigned, 17) X(s31, signed, 31)                   \
  X(u33, unsigned, 33) X(s63, signed, 63) X(u64, unsigned, 64)                 \
  X(s65, signed, 65) X(u100, unsigned, 100) X(s127, signed, 127)               \
  X(u128, unsigned, 128) X(s129, signed, 129) X(u192, unsigned, 192)           \
  X(s255, signed, 255) X(u256, unsigned, 256) X(s257, signed, 257)             \
  X(u777, unsigned, 777)

#define DECL(n, S, N)                                                          \
  typedef S _BitInt(N) n;                                                      \
  typedef struct { char c; n v; } S_##n;                                       \
  typedef struct { n v; int i; } R_##n;                                        \
  typedef struct { n v[2]; } A_##n;                                            \
  static void show_##n(const char *tag, n v) {                                 \
    printf(#n " %s:", tag);                                                    \
    for (int i = 0; i < N; i += 8)                                             \
      printf(" %02x", (unsigned)(unsigned char)(v >> i));                      \
    printf("\n");                                                              \
  }                                                                            \
  n id_##n(n a, n b);                                                          \
  n mix_##n(int x, n a, char y, n b, double d, n c, short z, n e, n f, int w); \
  S_##n st_##n(S_##n a, int x, S_##n b);                                       \
  R_##n rt_##n(int x, R_##n a, R_##n b, long y);                               \
  A_##n ar_##n(A_##n a, int x, A_##n b, A_##n c);                              \
  void va_##n(int count, ...);                                                 \
  void vs_##n(int count, ...);
TYPES(DECL)

#ifdef ABI_CALLEE
#define DEF(n, S, N)                                                           \
  n id_##n(n a, n b) {                                                         \
    show_##n("a", a);                                                          \
    show_##n("b", b);                                                          \
    printf("%d %d\n", a < b, a == b);                                          \
    return (n)((unsigned _BitInt(N))a + (unsigned _BitInt(N))b);               \
  }                                                                            \
  n mix_##n(int x, n a, char y, n b, double d, n c, short z, n e, n f, int w) { \
    printf(#n " mix %d %d %g %d %d\n", x, y, d, z, w);                         \
    show_##n("a", a);                                                          \
    show_##n("b", b);                                                          \
    show_##n("c", c);                                                          \
    show_##n("e", e);                                                          \
    show_##n("f", f);                                                          \
    return a ^ b ^ c ^ e ^ f;                                                  \
  }                                                                            \
  S_##n st_##n(S_##n a, int x, S_##n b) {                                      \
    printf(#n " st %d %d %d\n", a.c, x, b.c);                                  \
    show_##n("a.v", a.v);                                                      \
    show_##n("b.v", b.v);                                                      \
    b.v = a.v ^ b.v;                                                           \
    return b;                                                                  \
  }                                                                            \
  R_##n rt_##n(int x, R_##n a, R_##n b, long y) {                              \
    printf(#n " rt %d %d %d %ld\n", x, a.i, b.i, y);                           \
    show_##n("a.v", a.v);                                                      \
    show_##n("b.v", b.v);                                                      \
    a.v = a.v & b.v;                                                           \
    return a;                                                                  \
  }                                                                            \
  A_##n ar_##n(A_##n a, int x, A_##n b, A_##n c) {                             \
    printf(#n " ar %d\n", x);                                                  \
    show_##n("a0", a.v[0]);                                                    \
    show_##n("a1", a.v[1]);                                                    \
    show_##n("b1", b.v[1]);                                                    \
    show_##n("c0", c.v[0]);                                                    \
    a.v[0] = c.v[1];                                                           \
    return a;                                                                  \
  }                                                                            \
  void va_##n(int count, ...) {                                                \
    va_list ap;                                                                \
    va_start(ap, count);                                                       \
    for (int i = 0; i < count; i++) {                                          \
      n v = va_arg(ap, n);                                                     \
      show_##n("va", v);                                                       \
      printf("%d\n", va_arg(ap, int));                                         \
    }                                                                          \
    va_end(ap);                                                                \
  }                                                                            \
  void vs_##n(int count, ...) {                                                \
    va_list ap;                                                                \
    va_start(ap, count);                                                       \
    for (int i = 0; i < count; i++) {                                          \
      S_##n v = va_arg(ap, S_##n);                                             \
      show_##n("vs", v.v);                                                     \
      printf("%d %g\n", v.c, va_arg(ap, double));                              \
    }                                                                          \
    va_end(ap);                                                                \
  }
TYPES(DEF)

#else

// A value of type n with a pattern in every byte.
#define GEN(n, S, N)                                                           \
  static n gen_##n(int seed) {                                                 \
    unsigned _BitInt(N + 8) v = 0;                                             \
    for (int i = 0; i < N; i += 8)                                             \
      v = v << 8 | (unsigned _BitInt(N + 8))(unsigned char)(seed * 31 + i * 5 + 3); \
    return (n)v;                                                               \
  }                                                                            \
  static n dirty_##n(int seed) {                                               \
    return (n)((unsigned _BitInt(N))gen_##n(seed) + (unsigned _BitInt(N))gen_##n(seed + 1)); \
  }
TYPES(GEN)

#define RUN(n, S, N)                                                           \
  {                                                                            \
    printf(#n " %d %d %d %d %d %d\n", (int)sizeof(n), (int)_Alignof(n),        \
           (int)sizeof(S_##n), (int)offsetof(S_##n, v), (int)sizeof(R_##n),    \
           (int)sizeof(A_##n));                                                \
    show_##n("id", id_##n(gen_##n(1), gen_##n(2)));                            \
    show_##n("id", id_##n(dirty_##n(3), dirty_##n(4)));                        \
    show_##n("mix", mix_##n(1, dirty_##n(5), 2, gen_##n(6), 2.5, gen_##n(7), 3, \
                            dirty_##n(8), gen_##n(9), 4));                     \
    S_##n a = {1, gen_##n(10)}, b = {2, dirty_##n(11)};                        \
    S_##n c = st_##n(a, 7, b);                                                 \
    show_##n("st", c.v);                                                       \
    printf("%d\n", c.c);                                                       \
    R_##n ra = {gen_##n(12), 5}, rb = {dirty_##n(13), 6};                      \
    ra = rt_##n(8, ra, rb, 9);                                                 \
    show_##n("rt", ra.v);                                                      \
    printf("%d\n", ra.i);                                                      \
    A_##n x = {{gen_##n(14), gen_##n(15)}}, y = {{gen_##n(16), gen_##n(17)}};  \
    x = ar_##n(x, 3, y, y);                                                    \
    show_##n("ar", x.v[0]);                                                    \
    va_##n(4, dirty_##n(18), 1, gen_##n(19), 2, dirty_##n(20), 3, gen_##n(21), 4); \
    vs_##n(3, a, 1.5, b, 2.5, a, 3.5);                                         \
  }

int main(void) {
  TYPES(RUN)
  return 0;
}
#endif
