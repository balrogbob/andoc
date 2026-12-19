#include <stdio.h>
static int even(int n);
static int odd(int n) { return n == 0 ? 0 : even(n - 1) + 1; }
static int even(int n) { return n == 0 ? 1 : odd(n - 1) ^ 0; }
static long rec(int n) { return n <= 0 ? 0 : (long)n + rec(n - 1); }
int main(void) {
  printf("%d %d %ld\n", odd(9), even(10), rec(100));
  return 0;
}
