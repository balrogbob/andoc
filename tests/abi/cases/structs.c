// Structs of many sizes by value, in both directions and returned. Sizes
// above 16 bytes are passed and returned by reference; sizes that need more
// than the remaining GP registers go on the stack.
#include "../common.h"

#define BLOB(N) typedef struct { unsigned char b[N]; } Blob##N;
BLOB(1) BLOB(2) BLOB(3) BLOB(4) BLOB(5) BLOB(7) BLOB(8) BLOB(9) BLOB(12)
BLOB(15) BLOB(16) BLOB(17) BLOB(24) BLOB(32) BLOB(33)

typedef struct { long a; int b; short c; char d; } Mixed;   // size 16
typedef struct { char c; double d; } CD;                    // size 16
typedef struct { int a[5]; } I5;                            // size 20
typedef struct { long a, b, c; } L3;                        // size 24

#ifdef ABI_CALLEE
#define BODY(N)                                                                \
  Blob##N fn##N(int a, Blob##N v, long b, Blob##N w, int c) {                  \
    show_bytes("fn" #N " v", v.b, N);                                          \
    show_bytes("fn" #N " w", w.b, N);                                          \
    printf("fn" #N " scalars %d %ld %d\n", a, b, c);                           \
    for (int i = 0; i < N; i++)                                                \
      v.b[i] ^= (unsigned char)(w.b[i] + a + i);                               \
    return v;                                                                  \
  }                                                                            \
  Blob##N gn##N(long x0, long x1, long x2, long x3, long x4, long x5,          \
                long x6, Blob##N v, long z) {                                  \
    printf("gn" #N " %ld %ld %ld %ld %ld %ld %ld %ld\n", x0, x1, x2, x3, x4,   \
           x5, x6, z);                                                         \
    show_bytes("gn" #N " v", v.b, N);                                          \
    for (int i = 0; i < N; i++)                                                \
      v.b[i] ^= (unsigned char)(z + i);                                        \
    return v;                                                                  \
  }
#else
#define BODY(N)                                                                \
  Blob##N fn##N(int, Blob##N, long, Blob##N, int);                             \
  Blob##N gn##N(long, long, long, long, long, long, long, Blob##N, long);      \
  static void run_##N(void) {                                                  \
    Blob##N v, w, r;                                                           \
    fill(&v, N, 1);                                                            \
    fill(&w, N, 2);                                                            \
    r = fn##N(1, v, 2, w, 3);                                                  \
    show_bytes("fn" #N " ret", r.b, N);                                        \
    show_bytes("fn" #N " v", v.b, N);                                          \
    r = gn##N(1, 2, 3, 4, 5, 6, 7, w, 9);                                      \
    show_bytes("gn" #N " ret", r.b, N);                                        \
    show_bytes("gn" #N " w", w.b, N);                                          \
  }
#endif

BODY(1) BODY(2) BODY(3) BODY(4) BODY(5) BODY(7) BODY(8) BODY(9) BODY(12)
BODY(15) BODY(16) BODY(17) BODY(24) BODY(32) BODY(33)

// Structs with padding or int/float mixes: members are printed one by one.
#ifdef ABI_CALLEE
Mixed fm(int a, Mixed m, CD c, I5 i, L3 l, double d) {
  printf("fm %d %ld %d %d %d\n", a, m.a, m.b, m.c, m.d);
  printf("fm cd %d %.17g\n", c.c, c.d);
  printf("fm i5 %d %d %d %d %d\n", i.a[0], i.a[1], i.a[2], i.a[3], i.a[4]);
  printf("fm l3 %ld %ld %ld %.17g\n", l.a, l.b, l.c, d);
  m.a += a;
  m.b -= 1;
  return m;
}
CD fc(CD c, L3 l, Mixed m, int k) {
  printf("fc cd %d %.17g %ld %d\n", c.c, c.d, l.c, k);
  printf("fc mixed %ld %d %d %d\n", m.a, m.b, m.c, m.d);
  c.c = (char)(c.c + 1);
  c.d = c.d * 2;
  return c;
}
I5 fi(I5 i, int k, I5 j) {
  printf("fi %d %d %d %d %d k=%d\n", j.a[0], j.a[1], j.a[2], j.a[3], j.a[4], k);
  for (int n = 0; n < 5; n++)
    i.a[n] += j.a[n] + k;
  return i;
}
#else
Mixed fm(int, Mixed, CD, I5, L3, double);
CD fc(CD, L3, Mixed, int);
I5 fi(I5, int, I5);
static void run_mixed(void) {
  Mixed m = {100, 7, 3, 'x'};
  CD c = {'q', 1.25};
  I5 i = {{1, 2, 3, 4, 5}};
  L3 l = {10, 20, 30};
  Mixed r = fm(4, m, c, i, l, 0.5);
  printf("ret fm %ld %d %d %d\n", r.a, r.b, r.c, r.d);
  CD rc = fc(c, l, m, 9);
  printf("ret fc %d %.17g\n", rc.c, rc.d);
  I5 j = {{10, 20, 30, 40, 50}};
  I5 ri = fi(i, 6, j);
  printf("ret fi %d %d %d %d %d\n", ri.a[0], ri.a[1], ri.a[2], ri.a[3], ri.a[4]);
}
#endif

#ifndef ABI_CALLEE
int main(void) {
  run_1(); run_2(); run_3(); run_4(); run_5(); run_7(); run_8(); run_9();
  run_12(); run_15(); run_16(); run_17(); run_24(); run_32(); run_33();
  run_mixed();
  return 0;
}
#endif
