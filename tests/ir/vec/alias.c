/* Aliasing: overlapping source and destination in both directions, a[i] =
   a[i] + 1 (distance 0, no check), and distinct arrays through pointers. A
   forward dependence (a[i+1] = a[i]) must keep the scalar order. */
#include <stdio.h>
#include <stdint.h>

__attribute__((noinline)) void fwd(int32_t *a, int n) {           /* a[i+1] depends on a[i] */
  for (int i = 0; i < n; i++) a[i + 1] = a[i] + 3;
}
__attribute__((noinline)) void back(int32_t *a, int n) {          /* reads ahead of writes */
  for (int i = 0; i < n; i++) a[i] = a[i + 1] * 2 + 1;
}
__attribute__((noinline)) void inplace(float *a, int n) {         /* distance 0 */
  for (int i = 0; i < n; i++) a[i] = a[i] * 0.5f + 1.0f;
}
__attribute__((noinline)) void copy_shift(double *dst, const double *src, int n) {
  for (int i = 0; i < n; i++) dst[i] = src[i] + 1.0;
}
__attribute__((noinline)) void distinct(int32_t *restrict p, int32_t *restrict q, int n) {
  for (int i = 0; i < n; i++) p[i] = q[i] - p[i];
}
__attribute__((noinline)) void same_ptr(int32_t *p, int32_t *q, int n) {   /* may alias */
  for (int i = 0; i < n; i++) p[i] = q[i] * 2 + i;
}

__attribute__((noinline)) uint64_t ck32(const int32_t *a, int n) {
  uint64_t s = 1;
  for (int i = 0; i < n; i++) s = s * 1000003u + (uint32_t)a[i];
  return s;
}

int main(void) {
  for (int n = 0; n <= 17; n++) {
    int32_t a[40], b[40];
    for (int i = 0; i < 40; i++) { a[i] = i * 5 - 20; b[i] = 100 - i; }
    fwd(a, n);  printf("fwd %d %llu\n", n, (unsigned long long)ck32(a, 40));
    for (int i = 0; i < 40; i++) a[i] = i * 5 - 20;
    back(a, n); printf("back %d %llu\n", n, (unsigned long long)ck32(a, 40));
    for (int i = 0; i < 40; i++) a[i] = i * 5 - 20;
    distinct(b, a, n); printf("dist %d %llu\n", n, (unsigned long long)ck32(b, 40));
    same_ptr(a + 3, a, n); printf("self %d %llu\n", n, (unsigned long long)ck32(a, 40));
    for (int i = 0; i < 40; i++) a[i] = i * 5 - 20;
    same_ptr(a, a + 1, n); printf("shift %d %llu\n", n, (unsigned long long)ck32(a, 40));
    {
      float f[40];
      for (int i = 0; i < 40; i++) f[i] = (float)i;
      inplace(f, n);
      printf("inpl %d %g %g\n", n, f[0], f[n > 0 ? n - 1 : 0]);
    }
    {
      double s[40], dd[40];
      for (int i = 0; i < 40; i++) { s[i] = i * 0.5; dd[i] = 0; }
      copy_shift(dd + 1, s, n);
      printf("copy %d %g %g\n", n, dd[1], dd[n]);
      copy_shift(s, s + 1, n);
      printf("copy2 %d %g\n", n, s[0]);
    }
  }
  return 0;
}
