// Loops that walk with pointers, of all lengths around the size of a vector.
#include "test.h"

#define NI __attribute__((noinline))
#define FUNCS(T, n, S)                                                              \
  NI static S n##sum(T *p, T *e) { S s = 0; for (; p != e; p++) s += *p; return s; } \
  NI static void n##map(T *p, T *e, T *o, T k) { for (; p != e; p++, o++) *o = *p - k; } \
  NI static void n##less(T *p, T *e, T k) { for (; p < e; p++) *p = *p + k; }        \
  NI static void n##fill(T *p, T *e, T k) { while (p != e) *p++ = k; }               \
  NI static void n##both(T *p, T *q, T *e) { for (; q < e; p++, q++) *p += *q; }
FUNCS(int, i, long)
FUNCS(unsigned, u, unsigned long)
FUNCS(long, l, long)
FUNCS(float, f, float)
FUNCS(double, d, double)
NI static long wide(int *p, int *e, int k) { long s = 5; for (; p != e; p++) s += *p * k; return s; }

#define RUN(T, n)                                                                   \
  for (int len = 0; len < 40; len++) {                                              \
    T a[48], b[48];                                                                 \
    for (int i = 0; i < 48; i++) a[i] = i * 3 + 1, b[i] = 7;                        \
    long s = 0;                                                                     \
    for (int i = 0; i < len; i++) s += i * 3 + 4;                                   \
    bad += n##sum(a + 1, a + 1 + len) != s;                                         \
    n##map(a + 2, a + 2 + len, b + 3, 1);                                           \
    for (int i = 0; i < 48; i++) bad += b[i] != (i >= 3 && i < 3 + len ? (i - 1) * 3 : 7); \
    n##less(a + 1, a + 1 + len, 2);                                                 \
    for (int i = 0; i < 48; i++) bad += a[i] != i * 3 + 1 + (i >= 1 && i <= len ? 2 : 0); \
    n##fill(b, b + len, 9);                                                         \
    for (int i = 0; i < len; i++) bad += b[i] != 9;                                 \
    for (int i = 0; i < 48; i++) a[i] = 1;                                          \
    n##both(a + 1, a, a + len);  /* each sees the one before */                     \
    for (int i = 0; i < 48; i++) bad += a[i] != (i <= len ? i + 1 : 1);             \
    /* The end is not a whole number of elements away. */                          \
    for (int i = 0; i < 48; i++) a[i] = 0;                                          \
    n##less(a, (T *)((char *)(a + len) + 1), 1);                                    \
    for (int i = 0; i < 48; i++) bad += a[i] != (i <= len);                         \
    n##less(a + 5, a + 4, 1);                                                       \
    bad += a[5] != (5 <= len);                                                      \
  }

int main(void) {
  int bad = 0;
  RUN(int, i)
  RUN(unsigned, u)
  RUN(long, l)
  RUN(float, f)
  RUN(double, d)
  ASSERT(0, bad);
  int v[37];
  for (int i = 0; i < 37; i++)
    v[i] = (i - 18) * 10000000;
  ASSERT(1, wide(v, v + 37, 3) == 5);
  ASSERT(1, wide(v, v + 18, 3) == 5 - 30000000L * 171);
  printf("OK\n");
  return 0;
}
