/* Widened reductions: a 64-bit sum of 32-bit data (sign- and zero-extended,
   loaded directly or computed first), in 1-D and 2-D loops, with trip counts
   around the vector width and values that overflow 32 bits. Must match -O0
   exactly. */
#include <stdio.h>
__attribute__((noinline)) long isum(int n, const int *p) { long s = 0; for (int i = 0; i < n; i++) s += p[i]; return s; }
__attribute__((noinline)) unsigned long usum(int n, const unsigned *p) { unsigned long s = 0; for (int i = 0; i < n; i++) s += p[i]; return s; }
__attribute__((noinline)) long sqsum(long n, const int *p, int k) { long s = 5; for (long i = 0; i < n; i++) s += p[i] * k + 1; return s; }
__attribute__((noinline)) long sum2d(int n, int m, const int *p) { long s = 0; for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) s += p[i*m+j]; return s; }
__attribute__((noinline)) long both(int n, const int *p, int *q) { long s = 0; for (int i = 0; i < n; i++) { q[i] = p[i] + 1; s += q[i]; } return s; }
int main(void) {
  static int a[1003]; static unsigned u[1003];
  for (int i = 0; i < 1003; i++) { a[i] = (i % 2 ? 1 : -1) * (2000000000 - i * 7); u[i] = 4000000000u - (unsigned)i * 13; }
  for (int n = 0; n < 12; n++) printf("%ld ", isum(n, a)); printf("%ld\n", isum(1003, a));
  for (int n = 0; n < 12; n++) printf("%lu ", usum(n, u)); printf("%lu\n", usum(1003, u));
  for (int n = 0; n < 9; n++) printf("%ld ", sqsum(n, a + 1, 3)); printf("%ld\n", sqsum(1000, a, -7));
  printf("%ld %ld %ld\n", sum2d(31, 32, a), sum2d(7, 3, a), sum2d(0, 5, a));
  static int q[1003];
  printf("%ld ", both(1003, a, q)); { long t = 0; for (int i = 0; i < 1003; i++) t += q[i] * (long)(i + 1); printf("%ld\n", t); }
  return 0;
}
