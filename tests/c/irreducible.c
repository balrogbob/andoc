// Loops that can be entered at two places, with calls and many live values.
#include "test.h"

static volatile int sink;
__attribute__((noinline)) static long tick(long x) { sink = (int)x; return x + 1; }

// Two loops whose headers choose between two blocks of their bodies, and a path
// around them that needs the same values.
__attribute__((noinline)) static long meet(long *a, long *b, long *lo, long *hi, long k) {
  long n = 0, p = a[0], q = a[1], r = b[0], s = b[1], *l2 = lo, *h2 = hi;
  if (k == 1) {
    n = tick(p) + q;
    return n + r * s + a[3] + b[3];
  }
  while (lo == hi ? p < q : lo < hi) {
    n = tick(n) + r;
    if (n & 1)
      lo++;
    hi--;
    p += s;
  }
  while (l2 == h2 ? q < s : l2 < h2) {
    n = tick(n) + s;
    if (n & 2)
      l2++;
    h2--;
    q += r;
  }
  return n + a[0] + b[1] + p + q + r + s + k + (hi - lo) + (h2 - l2);
}

__attribute__((noinline)) static long jump_in(long *a, long n, long k) {
  long s = 0, i = 0, p = a[0], q = a[1], r = a[2], t = a[3], u = a[4];
  if (k > 100)
    return tick(p) + q + r + t + u + a[1] + n;
  if (k & 1)
    goto odd;
even:
  s = tick(s) + p;
  if (++i >= n)
    goto out;
odd:
  s = tick(s) + q * r;
  if (++i < n)
    goto even;
out:
  return s * 3 + p + q + r + t + u + a[2] + n + k;
}

int main(void) {
  long a[] = {3, 4, 5, 6, 7}, b[] = {10, 1, 12, 13, 14, 15, 16, 17};
  ASSERT(4 + 4 + 10 + 6 + 13, meet(a, b, b, b + 7, 1));
  ASSERT(45, meet(a, b, b, b + 1, 0));
  ASSERT(143, meet(a, b, b, b + 7, 2));
  ASSERT(4 + 4 + 5 + 6 + 7 + 4 + 5, jump_in(a, 5, 101));
  ASSERT((3 * 4 + 2 * 21) * 3 + 25 + 5 + 5 + 2, jump_in(a, 5, 2));
  ASSERT((2 * 4 + 3 * 21) * 3 + 25 + 5 + 5 + 3, jump_in(a, 5, 3));
  printf("OK\n");
  return 0;
}
