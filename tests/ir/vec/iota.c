/* Loop counters used as data (iota): integer fills with steps and offsets,
   int-to-float lanes, reductions over the counter, a start other than 0,
   and trip counts around the vector width. Must match -O0 exactly. */
#include <stdio.h>
#include <stdint.h>
__attribute__((noinline)) void fill(int n, int *a) { for (int i = 0; i < n; i++) a[i] = i; }
__attribute__((noinline)) void fill3(int n, int *a, int k) { for (int i = 0; i < n; i++) a[i] = i * 3 + k; }
__attribute__((noinline)) void lfill(long n, long *a) { for (long i = 0; i < n; i++) a[i] = i; }
__attribute__((noinline)) void ffill(int n, float *a, float h) { for (int i = 0; i < n; i++) a[i] = (float)i * h; }
__attribute__((noinline)) void dfill(long n, double *a, double h) { for (long i = 0; i < n; i++) a[i] = (double)i * h; }
__attribute__((noinline)) int isum(int n) { int s = 0; for (int i = 0; i < n; i++) s += i; return s; }
__attribute__((noinline)) int wsum(int n, const int *a) { int s = 0; for (int i = 0; i < n; i++) s += a[i] * i; return s; }
__attribute__((noinline)) void fromk(int lo, int hi, int *a) { for (int i = lo; i < hi; i++) a[i] = i - lo; }
int main(void) {
  static int a[1003]; static long la[1003]; static float fa[1003]; static double da[1003];
  for (int n = 0; n < 12; n++) { fill(n, a); for (int i = 0; i < n; i++) printf("%d ", a[i]); printf("| "); }
  printf("\n");
  fill3(1003, a, -5); { long s = 0; for (int i = 0; i < 1003; i++) s += a[i] * (long)(i + 1); printf("%ld\n", s); }
  lfill(1001, la); { long s = 0; for (int i = 0; i < 1001; i++) s += la[i] * (i + 7); printf("%ld\n", s); }
  ffill(1003, fa, 0.25f); { double s = 0; for (int i = 0; i < 1003; i++) s += fa[i] * (i % 7); printf("%.3f\n", s); }
  dfill(1001, da, 0.5); { double s = 0; for (int i = 0; i < 1001; i++) s += da[i] * (i % 5); printf("%.3f\n", s); }
  for (int n = 0; n < 20; n++) printf("%d ", isum(n)); printf("%d\n", isum(1000));
  for (int i = 0; i < 1003; i++) a[i] = i % 11 - 5;
  for (int n = 0; n < 9; n++) printf("%d ", wsum(n, a)); printf("%d\n", wsum(1003, a));
  for (int i = 0; i < 1003; i++) a[i] = -1;
  fromk(3, 14, a); fromk(100, 1003, a); { long s = 0; for (int i = 0; i < 1003; i++) s += a[i] * (long)(i + 1); printf("%ld\n", s); }
  return 0;
}
