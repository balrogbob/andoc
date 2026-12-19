/* Loops that must stay scalar: a call in the body, and mixed element sizes
   (int and long in one loop). The results must still match -O0. */
#include <stdio.h>
#include <stdint.h>

static int g_sum;
__attribute__((noinline)) int bump(int v) { g_sum += v; return v * 2; }

__attribute__((noinline)) void with_call(int32_t *a, const int32_t *b, int n) {
  for (int i = 0; i < n; i++) a[i] = bump(b[i]) + a[i];
}
__attribute__((noinline)) void mixed(int32_t *a, const int64_t *b, int n) {
  for (int i = 0; i < n; i++) a[i] = (int32_t)(b[i] >> 3) + a[i];
}
__attribute__((noinline)) int64_t mixed_sum(const int32_t *a, int n) {
  int64_t s = 0;
  for (int i = 0; i < n; i++) s += a[i] * (int64_t)a[i];
  return s;
}

int main(void) {
  int32_t a[40], b[40];
  int64_t l[40];
  for (int i = 0; i < 40; i++) { a[i] = i; b[i] = i * 3 - 7; l[i] = (int64_t)i * 123456789 - 99; }
  for (int n = 0; n <= 17; n++) {
    with_call(a, b, n);
    mixed(a, l, n);
    printf("%d %d %d %lld\n", n, g_sum, a[n > 0 ? n - 1 : 0], (long long)mixed_sum(a, n));
  }
  return 0;
}
