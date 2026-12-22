#include <stdio.h>

int cb(long x);
int tb(long x);

int main(void) {
  printf("%d %d %d\n", cb(0), cb(1) * tb(8), tb(0));
  return 0;
}
