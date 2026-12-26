// Loops that load what they stored an iteration earlier (src/ir_carry.c). Each is
// compiled twice: with volatile accesses it must do the same.
#include "test.h"

#define N 40
typedef signed char i8;
typedef unsigned char u8;
typedef unsigned short u16;
typedef long long i64;

#define KERNEL(name, T, U, from, to, step, body)                                                 \
  __attribute__((noinline)) U name(T *a, T *b, long n) {                                         \
    U s = 0;                                                                                     \
    for (long i = from; i < to; i += step) body                                                  \
    return s;                                                                                    \
  }                                                                                              \
  __attribute__((noinline)) U name##_v(volatile T *a, volatile T *b, long n) {                   \
    U s = 0;                                                                                     \
    for (long i = from; i < to; i += step) body                                                  \
    return s;                                                                                    \
  }                                                                                              \
  static int test_##name(void) {                                                                 \
    int bad = 0;                                                                                 \
    for (long n = 0; n < N - 4; n += n < 9 ? 1 : 7)                                              \
      for (int d = -1; d <= 4; d++) { /* -1: two arrays, else b = a + d */                       \
        T x[2][2 * N], y[2][2 * N];                                                              \
        for (int i = 0; i < 2 * N; i++)                                                          \
          x[0][i] = x[1][i] = (T)(i * 37 % 23 - 9), y[0][i] = y[1][i] = (T)(i * 11 % 17 + 1);    \
        U p = name(x[0] + 4, d < 0 ? y[0] + 4 : x[0] + 4 + d, n);                                \
        U q = name##_v(x[1] + 4, d < 0 ? y[1] + 4 : x[1] + 4 + d, n);                            \
        bad += p != q || memcmp(x[0], x[1], sizeof x[0]) || memcmp(y[0], y[1], sizeof y[0]);     \
      }                                                                                          \
    return bad;                                                                                  \
  }

KERNEL(prefix_int, int, long, 1, n, 1, { a[i] = a[i - 1] + b[i]; s += a[i]; })
KERNEL(prefix_i64, i64, i64, 1, n, 1, { a[i] += a[i - 1] ^ i; })
KERNEL(filter, double, double, 1, n, 1, { a[i] = b[i] - a[i - 1] * 0.5; s += a[i]; })
KERNEL(filter_f, float, float, 2, n, 1, { a[i] = b[i] + a[i - 1] * 0.5f - a[i - 2] * 0.25f; })
KERNEL(bytes, i8, int, 1, n, 1, { a[i] = a[i - 1] * 3 + 100; s += a[i - 1]; })
KERNEL(ubytes, u8, int, 1, n, 1, { a[i] = a[i - 1] * 3 + 100; s += a[i - 1] >> 1; })
KERNEL(shorts, u16, i64, 1, n, 1, { a[i] = a[i - 1] * 777 + b[i]; s += a[i - 1]; })
KERNEL(backwards, int, int, 0, n, 1, { a[n - i] = a[n - i + 1] * 2 + b[i]; })
KERNEL(by_two, int, int, 2, n, 2, { a[i] = a[i - 2] + b[i]; a[i + 1] = a[i - 1] - b[i]; })
KERNEL(by_two_one, int, int, 2, n, 2, { a[i] = a[i - 1] + b[i]; s ^= a[i]; })
KERNEL(other_store, int, int, 1, n, 1, { a[i] = a[i - 1] + 3; b[i] = i; s += a[i]; })
KERNEL(store_after, int, int, 1, n, 1, { a[i] = a[i - 1] + 3; b[i + 1] = i; s += b[i]; })
KERNEL(store_twice, int, int, 1, n, 1, { a[i] = a[i - 1] + 3; a[i] = a[i] * 2 + 1; })
KERNEL(over_next, int, int, 1, n, 1, { a[i] = a[i - 1] + 3; a[i + 1] = 7; s += a[i]; })
KERNEL(over_last, int, int, 1, n, 1, { a[i] = a[i - 1] + 3; a[i - 1] = i; })
KERNEL(stencil, int, long, 1, n, 1, { s += b[i] = (a[i] + b[i - 1] + b[i + 1]) & 0xffff; })
KERNEL(swap_first, int, int, 1, n, 1, { int t = a[i - 1]; a[i - 1] = a[i]; a[i] = t; })
KERNEL(shifted, int, int, 1, n, 1, { a[i - 1] = b[i]; s += a[i]; })

__attribute__((noinline)) int fold_halves(unsigned *a, int n) {   // the load has another size
  int s = 0;
  for (long i = 1; i < n; i++) {
    s += ((unsigned char *)&a[i - 1])[2];
    a[i] = a[i] * 70001 + s;
  }
  return s;
}

int grid[8][8];
__attribute__((noinline)) int in_global(int n) {
  int s = 0;
  for (int k = 0; k < 3; k++)
    for (int y = 1; y < n; y++)
      for (int x = 1; x < n; x++)
        s += grid[y][x] = grid[y - 1][x] + grid[y][x - 1] + 1;
  return s;
}

int main() {
  ASSERT(0, test_prefix_int());
  ASSERT(0, test_prefix_i64());
  ASSERT(0, test_filter());
  ASSERT(0, test_filter_f());
  ASSERT(0, test_bytes());
  ASSERT(0, test_ubytes());
  ASSERT(0, test_shorts());
  ASSERT(0, test_backwards());
  ASSERT(0, test_by_two());
  ASSERT(0, test_by_two_one());
  ASSERT(0, test_other_store());
  ASSERT(0, test_store_after());
  ASSERT(0, test_store_twice());
  ASSERT(0, test_over_next());
  ASSERT(0, test_over_last());
  ASSERT(0, test_stencil());
  ASSERT(0, test_swap_first());
  ASSERT(0, test_shifted());
  unsigned h[5] = {0x12345678, 1, 2, 3, 4};
  ASSERT(58, fold_halves(h, 5));
  ASSERT(0, in_global(1));
  ASSERT(38415, in_global(8));
  printf("OK\n");
  return 0;
}
