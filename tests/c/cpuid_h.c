// <cpuid.h>: what the processor says, in the shape GCC gives it.
#include <stdio.h>
#include <string.h>
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
static int check(void) {
  unsigned a = 0, b = 0, c = 0, d = 0, sig = 0, v[4] = {0};
  int info[4];
  if (__get_cpuid_max(0, &sig) < 1)
    return 1;
  __cpuid(0, a, b, c, d);
  v[0] = b, v[1] = d, v[2] = c;
  if (sig != b || strlen((char *)v) != 12)
    return 2;
  if (!__get_cpuid(1, &a, &b, &c, &d) || !(d & bit_SSE2) || !(d & bit_CMOV))
    return 3;
  if (__get_cpuid(0x7fffffff, &a, &b, &c, &d))
    return 4;
  if (__get_cpuid_count(7, 0, &a, &b, &c, &d)) {
    __cpuidex(info, 7, 0);
    if ((unsigned)info[1] != b)
      return 5;
  }
  return 0;
}
#else
static int check(void) { return 0; }
#endif
int main(void) {
  int r = check();
  if (r)
    printf("failed: %d\n", r);
  else
    printf("OK\n");
  return r;
}
