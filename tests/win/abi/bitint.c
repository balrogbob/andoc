// _BitInt(N) in the Windows x64 convention, which Microsoft does not define:
// as in Clang, up to 64 bits it is the smallest integer type that holds it,
// above that an array of 64-bit limbs, passed and returned like a structure
// (by reference from 128 bits up, in memory). mingw gcc may lack the type, so
// a compiler without it gets those equivalent types here.
#include "common.h"

#ifdef __BITINT_MAXWIDTH__
#define BIG(N) typedef unsigned _BitInt(N) b##N;
typedef _BitInt(7) s7;
typedef _BitInt(13) s13;
typedef _BitInt(31) s31;
typedef unsigned _BitInt(33) u33;
typedef _BitInt(64) s64;
#else
#define BIG(N) typedef struct { u64 w[(N + 63) / 64]; } b##N;
typedef signed char s7;
typedef short s13;
typedef int s31;
typedef u64 u33;
typedef i64 s64;
#endif
BIG(65) BIG(100) BIG(128) BIG(129) BIG(256) BIG(777)

typedef struct { char c; b100 v; } S100;
typedef struct { s13 a; s7 b; } P;

s31 small(s7 a, s13 b, s31 c, u33 d, s64 e, s7 f, u33 g);
P pair(P a, int x, P b);
S100 st(S100 a, int x, S100 b);
void va(int n, ...);
#define DECL(N) b##N big##N(int x, b##N a, double d, b##N b, char y, b##N c);
DECL(65) DECL(100) DECL(128) DECL(129) DECL(256) DECL(777)

#ifdef ABI_CALLEE
s31 small(s7 a, s13 b, s31 c, u33 d, s64 e, s7 f, u33 g) {
  printf("small %d %d %d %llx %lld %d %llx\n", (int)a, (int)b, (int)c, (u64)d, (i64)e, (int)f, (u64)g);
  return (s31)((int)a + (int)b);
}
P pair(P a, int x, P b) {
  printf("pair %d %d %d %d %d %d\n", (int)a.a, (int)a.b, x, (int)b.a, (int)b.b, (int)sizeof a);
  return b;
}
S100 st(S100 a, int x, S100 b) {
  printf("st %d %d %d %d\n", a.c, x, b.c, (int)sizeof a);
  show_bytes("a", &a.v, sizeof a.v);
  show_bytes("b", &b.v, sizeof b.v);
  a.v = b.v;
  return a;
}
#define DEF(N)                                                                 \
  b##N big##N(int x, b##N a, double d, b##N b, char y, b##N c) {               \
    printf("big" #N " %d %g %d %d %d\n", x, d, y, (int)sizeof a, (int)_Alignof(b##N)); \
    show_bytes("a", &a, sizeof a);                                             \
    show_bytes("b", &b, sizeof b);                                             \
    show_bytes("c", &c, sizeof c);                                             \
    a = c; /* the caller's copy must not change */                             \
    return x ? b : a;                                                          \
  }
DEF(65) DEF(100) DEF(128) DEF(129) DEF(256) DEF(777)
void va(int n, ...) {
  va_list ap;
  va_start(ap, n);
  for (int i = 0; i < n; i++) {
    b100 a = va_arg(ap, b100);
    b777 b = va_arg(ap, b777);
    show_bytes("va", &a, sizeof a);
    show_bytes("va", &b, sizeof b);
    printf("%lld\n", (i64)va_arg(ap, s64));
  }
  va_end(ap);
}
#else
#define GEN(N)                                                                 \
  static b##N gen##N(int seed) {                                               \
    u64 w[(N + 63) / 64];                                                      \
    b##N v;                                                                    \
    fill(w, sizeof w, seed);                                                   \
    if (N % 64) w[N / 64] &= ((u64)1 << N % 64) - 1;                           \
    memcpy(&v, w, sizeof v);                                                   \
    return v;                                                                  \
  }
GEN(65) GEN(100) GEN(128) GEN(129) GEN(256) GEN(777)
#define RUN(N)                                                                 \
  {                                                                            \
    b##N a = gen##N(1), r = big##N(0, a, 1.5, gen##N(2), 3, gen##N(4));        \
    show_bytes("r", &r, sizeof r);                                             \
    r = big##N(5, a, 2.5, gen##N(3), 6, a);                                    \
    show_bytes("r", &r, sizeof r);                                             \
    show_bytes("arg", &a, sizeof a);                                           \
  }
int main(void) {
  printf("%d\n", (int)small(-64, 4095, -1073741823, 0x1ffffffffull, -5, 63, 0x100000001ull));
  P p = {-4096, 63}, q = {17, -1};
  p = pair(p, 9, q);
  printf("%d %d\n", (int)p.a, (int)p.b);
  RUN(65) RUN(100) RUN(128) RUN(129) RUN(256) RUN(777)
  S100 s = {1, gen100(7)}, t = {2, gen100(8)};
  s = st(s, 3, t);
  show_bytes("s", &s.v, sizeof s.v);
  va(2, gen100(9), gen777(10), (s64)-11, gen100(12), gen777(13), (s64)14);
  return 0;
}
#endif
