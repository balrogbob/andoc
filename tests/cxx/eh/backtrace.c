// backtrace.c - the C library's backtrace() through andoc's frames.
#include <execinfo.h>
#include <stdio.h>

int main(void);

static __attribute__((noinline)) int deep(int n) {
  if (n)
    return deep(n - 1) + 1;
  void *pc[64];
  int count = backtrace(pc, 64), at = -1;
  for (int i = 0; i < count; i++)
    if ((char *)pc[i] > (char *)main && (char *)pc[i] < (char *)main + 64)
      at = i;
  printf("main is frame %d of %d\n", at, count);
  return at == 10 ? 0 : 100;
}

int main(void) { return deep(9) - 9; }
