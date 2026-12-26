// The system register functions of <arm_acle.h>, and its prefetches.
#include <stdio.h>
#ifdef __aarch64__
#include <arm_acle.h>
#ifndef __arm_rsr64
#define SKIP
#endif
#else
#define SKIP
#endif

int main(void) {
#ifndef SKIP
  int x = 5;
  __arm_wsr64("fpsr", 0x11);
  if (__arm_rsr64("fpsr") != 0x11 || __arm_rsr("fpsr") != 0x11)
    return 1;
  __arm_wsr("fpsr", 3);
  if (__arm_rsr("fpsr") != 3)
    return 2;
  __arm_wsrf64("tpidr_el0", __arm_rsrf64("tpidr_el0"));
  __arm_wsrp("tpidr_el0", __arm_rsrp("tpidr_el0"));
  if (!__arm_rsrp("tpidr_el0"))
    return 3;
  __arm_wsrf("fpsr", 0x1p-149f);
  if (__arm_rsrf("fpsr") != 0x1p-149f)
    return 4;
  __pld(&x);
  __pldx(1, 2, 1, &x);
  __pli(&x);
  __plix(1, 0, &x);
  if (x != 5)
    return 5;
#endif
  puts("OK");
  return 0;
}
