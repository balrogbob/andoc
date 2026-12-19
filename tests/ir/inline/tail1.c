#include <stdio.h>
static long fib(long n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static long sumto(long n, long acc) { if (n == 0) return acc; return sumto(n - 1, acc + n); }
static int mulfact(int n, int acc) { if (n <= 1) return acc; return mulfact(n - 1, acc * n); }
static unsigned orall(unsigned n) { if (n == 0) return 0; return n | orall(n >> 1); }
static int xorcount(int n) { if (n <= 0) return 7; return 3 ^ xorcount(n - 1); }
static int andall(int n) { if (n == 0) return -1; return (n & 0xff) & andall(n - 1); }
static void count_down(int n, int *p) { if (n == 0) return; (*p)++; count_down(n - 1, p); }
static long mixed(int n) { if (n < 3) return 10; if (n & 1) return mixed(n - 1); return 1 + mixed(n - 2); }
static int addpair(int n) { int x = n * 2; if (n <= 0) return 0; return 5 + addpair(n - 1) + x * 0; }
static int aliased(int n) {
  int r;
  if (n <= 0) return 1;
  r = aliased(n - 1);
  return r + n;
}
static int wraps(int n) { if (n == 0) return 0; return wraps(n - 1) + 1; }
static int addrof(int n) {
  int local = n;
  int *p = &local;
  if (n == 0) return *p;
  *p += 1;
  return addrof(n - 1) + *p;
}
int main(void) {
  int c = 0;
  printf("%ld %ld\n", fib(20), sumto(100000, 0));
  printf("%d %u\n", mulfact(10, 1), orall(0x5a5u));
  printf("%d %d %d\n", xorcount(5), andall(9), addpair(40));
  count_down(1000, &c);
  printf("%d %ld %d %d %d\n", c, mixed(30), aliased(50), wraps(100), addrof(10));
  return 0;
}
