/* Aggregates by value next to inlining and tail recursion. The inliner must
 * leave the aggregate callees and the aggregate tail recursion alone, while
 * the scalar callers and the scalar tail recursion still optimize. Output
 * must be the same at -O0 and -O2. */
#include <stdio.h>

struct P { long a, b; };
struct Q { double x; int n; };

static struct P mkp(long a) { struct P p; p.a = a; p.b = a * 3; return p; }
static long sump(struct P p) { return p.a + p.b; }
static long wrap(long a) { return sump(mkp(a)) + 1; }

static struct Q mkq(int n) { struct Q q; q.x = n * 0.5; q.n = n; return q; }
static long sumq(struct Q q, int k) { return (long)q.x + q.n + k; }
static long callq(int n) { return sumq(mkq(n), n) * 2; }

/* Tail recursion through an aggregate: must not become a loop. */
static struct P rec(struct P acc, int n) {
  if (n == 0) return acc;
  acc.a += n;
  return rec(acc, n - 1);
}
static long useagg(int n) { return sump(rec(mkp(0), n)); }

/* Scalar tail recursion beside the aggregate code. */
static long countdown(long acc, int n) {
  if (n == 0) return acc;
  return countdown(acc + n, n - 1);
}

int main(void) {
  printf("%ld\n", wrap(4));
  printf("%ld\n", callq(6));
  printf("%ld\n", useagg(5));
  printf("%ld\n", countdown(0, 100));
  return 0;
}
