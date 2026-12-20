// Aggregates of every size from 1 to 33 bytes by value and as results: 1, 2,
// 4 and 8 bytes travel as integers, every other size as a pointer to a copy
// (arguments) or through the hidden result pointer (results). Each is passed
// in a register slot and in a stack slot, after a floating argument. Also
// structs of floats and doubles (which go in integer registers too), arrays
// inside structs, unions, and a callee that modifies its copy.
#include "common.h"

#define BLOB(N) typedef struct { unsigned char b[N]; } Blob##N;
#define SIZES(X) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) \
  X(13) X(14) X(15) X(16) X(17) X(18) X(19) X(20) X(21) X(22) X(23) X(24) X(25)   \
  X(26) X(27) X(28) X(29) X(30) X(31) X(32) X(33)
SIZES(BLOB)

typedef struct { float f; } F1;
typedef struct { double d; } D1;
typedef struct { float a, b; } F2;
typedef struct { double a, b; } D2;
typedef struct { float a[3]; } F3;
typedef struct { int i; float f; } IF;
typedef struct { char c; short s; } CS;          // 4 bytes with padding
typedef struct { char c; double d; } CD;         // 16
typedef union { double d; i64 l; char c[8]; } U8;
typedef union { char c[3]; } U3;
typedef struct { int a[5]; } I5;
typedef struct { i64 a, b, c; } L3;

#ifdef ABI_CALLEE
#define BODY(N)                                                                \
  Blob##N fn##N(int a, Blob##N v, double d, Blob##N w, int c) {                \
    show_bytes("fn" #N " v", v.b, N);                                          \
    show_bytes("fn" #N " w", w.b, N);                                          \
    printf("fn" #N " scalars %d %.17g %d\n", a, d, c);                         \
    for (int i = 0; i < N; i++)                                                \
      v.b[i] ^= (unsigned char)(w.b[i] + a + i);                               \
    w.b[0] = 0;                                                                \
    return v;                                                                  \
  }                                                                            \
  Blob##N gn##N(i64 x0, double x1, int x2, float x3, i64 x4, Blob##N v,        \
                double z, Blob##N u) {                                         \
    printf("gn" #N " %lld %.17g %d %.9g %lld %.17g\n", x0, x1, x2, x3, x4, z);  \
    show_bytes("gn" #N " v", v.b, N);                                          \
    show_bytes("gn" #N " u", u.b, N);                                          \
    for (int i = 0; i < N; i++)                                                \
      v.b[i] ^= (unsigned char)(u.b[i] + i);                                   \
    return v;                                                                  \
  }                                                                            \
  Blob##N hn##N(void) {                                                        \
    Blob##N r;                                                                 \
    fill(&r, N, N + 5);                                                        \
    return r;                                                                  \
  }
#else
#define BODY(N)                                                                \
  Blob##N fn##N(int, Blob##N, double, Blob##N, int);                           \
  Blob##N gn##N(i64, double, int, float, i64, Blob##N, double, Blob##N);       \
  Blob##N hn##N(void);                                                         \
  static void run_##N(void) {                                                  \
    Blob##N v, w, r;                                                           \
    fill(&v, N, 1);                                                            \
    fill(&w, N, 2);                                                            \
    r = fn##N(1, v, 2.5, w, 3);                                                \
    show_bytes("fn" #N " ret", r.b, N);                                        \
    show_bytes("fn" #N " v", v.b, N);                                          \
    show_bytes("fn" #N " w", w.b, N);                                          \
    r = gn##N(1, 2.5, 3, 4.5f, 5, w, 6.5, v);                                  \
    show_bytes("gn" #N " ret", r.b, N);                                        \
    show_bytes("gn" #N " w", w.b, N);                                          \
    r = hn##N();                                                               \
    show_bytes("hn" #N " ret", r.b, N);                                        \
  }
#endif
SIZES(BODY)

#ifdef ABI_CALLEE
F1 ff1(F1 a, F1 b) { printf("ff1 %.9g %.9g\n", a.f, b.f); a.f += b.f; return a; }
D1 fd1(double x, D1 a, D1 b, D1 c, D1 d, D1 e) {
  printf("fd1 %.17g %.17g %.17g %.17g %.17g %.17g\n", x, a.d, b.d, c.d, d.d, e.d);
  a.d = a.d * b.d + c.d - d.d + e.d + x;
  return a;
}
F2 ff2(F2 a, int k, F2 b) { printf("ff2 %.9g %.9g %d %.9g %.9g\n", a.a, a.b, k, b.a, b.b); a.a -= b.b; return a; }
D2 fd2(D2 a, D2 b, double x) {
  printf("fd2 %.17g %.17g %.17g %.17g %.17g\n", a.a, a.b, b.a, b.b, x);
  a.a += b.b; a.b *= x;
  b.a = 0;
  return a;
}
F3 ff3(F3 a, float x, F3 b) {
  printf("ff3 %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n", a.a[0], a.a[1], a.a[2], x, b.a[0], b.a[1], b.a[2]);
  for (int i = 0; i < 3; i++) a.a[i] += b.a[i] * x;
  return a;
}
IF fif(IF a, double d, IF b) { printf("fif %d %.9g %.17g %d %.9g\n", a.i, a.f, d, b.i, b.f); a.i += b.i; a.f *= b.f; return a; }
CS fcs(CS a, CS b, CS c, CS d, CS e) {
  printf("fcs %d %d %d %d %d %d %d %d %d %d\n", a.c, a.s, b.c, b.s, c.c, c.s, d.c, d.s, e.c, e.s);
  a.s = (short)(a.s + e.s);
  return a;
}
CD fcd(CD a, CD b) { printf("fcd %d %.17g %d %.17g\n", a.c, a.d, b.c, b.d); a.d -= b.d; a.c++; return a; }
U8 fu8(U8 a, U8 b) { printf("fu8 %lld %lld\n", a.l, b.l); a.l ^= b.l; return a; }
U3 fu3(U3 a) { show_bytes("fu3", a.c, 3); a.c[1]++; return a; }
I5 fi5(I5 a, int k, I5 b) {
  printf("fi5 %d %d %d %d %d k=%d\n", b.a[0], b.a[1], b.a[2], b.a[3], b.a[4], k);
  for (int n = 0; n < 5; n++) a.a[n] += b.a[n] + k;
  return a;
}
L3 fl3(L3 a, L3 b, L3 c, L3 d, L3 e, L3 f) {
  printf("fl3 %lld %lld %lld %lld %lld %lld\n", a.a, b.b, c.c, d.a, e.b, f.c);
  a.a += f.c; a.b += e.b; a.c += d.a;
  return a;
}
// A struct result chain: the result of one call passed straight to another.
L3 chain(L3 x) { x.a++; x.b--; x.c *= 2; return x; }
#else
F1 ff1(F1, F1);
D1 fd1(double, D1, D1, D1, D1, D1);
F2 ff2(F2, int, F2);
D2 fd2(D2, D2, double);
F3 ff3(F3, float, F3);
IF fif(IF, double, IF);
CS fcs(CS, CS, CS, CS, CS);
CD fcd(CD, CD);
U8 fu8(U8, U8);
U3 fu3(U3);
I5 fi5(I5, int, I5);
L3 fl3(L3, L3, L3, L3, L3, L3);
L3 chain(L3);

int main(void) {
#define RUN(N) run_##N();
  SIZES(RUN)
  F1 a1 = {1.5f}, b1 = {2.25f};
  printf("ff1 %.9g\n", ff1(a1, b1).f);
  D1 d1 = {1.5}, d2 = {-2.5}, d3 = {3.25}, d4 = {0.125}, d5 = {100};
  printf("fd1 %.17g\n", fd1(0.5, d1, d2, d3, d4, d5).d);
  F2 f2a = {1, 2}, f2b = {3, 4};
  F2 f2r = ff2(f2a, 7, f2b);
  printf("ff2 %.9g %.9g\n", f2r.a, f2r.b);
  D2 g1 = {1.25, 2.5}, g2 = {3.75, -4};
  D2 g3 = fd2(g1, g2, 3);
  printf("fd2 %.17g %.17g %.17g\n", g3.a, g3.b, g2.a);
  F3 h1 = {{1, 2, 3}}, h2 = {{4, 5, 6}};
  F3 h3 = ff3(h1, 0.5f, h2);
  printf("ff3 %.9g %.9g %.9g\n", h3.a[0], h3.a[1], h3.a[2]);
  IF i1 = {3, 1.5f}, i2 = {4, 2.5f};
  IF i3 = fif(i1, 9.75, i2);
  printf("fif %d %.9g\n", i3.i, i3.f);
  CS c1 = {1, 1000}, c2 = {2, 2000}, c3 = {3, -3000}, c4 = {4, 4000}, c5 = {5, 5000};
  CS c6 = fcs(c1, c2, c3, c4, c5);
  printf("fcs %d %d\n", c6.c, c6.s);
  CD e1 = {9, 1.5}, e2 = {-9, 0.25};
  CD e3 = fcd(e1, e2);
  printf("fcd %d %.17g %d\n", e3.c, e3.d, e1.c);
  U8 u1, u2;
  u1.l = 0x123456789abcdefll;
  u2.l = -77;
  printf("fu8 %lld\n", fu8(u1, u2).l);
  U3 u3 = {{7, 8, 9}};
  U3 u4 = fu3(u3);
  show_bytes("fu3 ret", u4.c, 3);
  I5 j1 = {{1, 2, 3, 4, 5}}, j2 = {{10, 20, 30, 40, 50}};
  I5 j3 = fi5(j1, 100, j2);
  printf("fi5 %d %d %d %d %d\n", j3.a[0], j3.a[1], j3.a[2], j3.a[3], j3.a[4]);
  L3 l1 = {1, 2, 3}, l2 = {4, 5, 6}, l3 = {7, 8, 9}, l4 = {10, 11, 12}, l5 = {13, 14, 15}, l6 = {16, 17, 18};
  L3 l7 = fl3(l1, l2, l3, l4, l5, l6);
  printf("fl3 %lld %lld %lld\n", l7.a, l7.b, l7.c);
  L3 l8 = chain(chain(chain(l1)));
  printf("chain %lld %lld %lld\n", l8.a, l8.b, l8.c);
  printf("chain2 %lld\n", fl3(chain(l1), chain(l2), l3, chain(l4), l5, chain(l6)).c);
  return 0;
}
#endif
