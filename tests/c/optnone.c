// optnone and optimize("O0"): the function is compiled as with -O0. The program changes
// the rounding between two equal operations.
#include <stdio.h>
#ifdef __x86_64__
static inline void rounding(int up) { unsigned v = 0x1f80 | (up ? 2 : 1) << 13; __asm__ volatile("ldmxcsr %0" : : "m"(v)); }
#else
static inline void rounding(int up) { unsigned long v = (up ? 1ul : 2ul) << 22; __asm__ volatile("msr fpcr, %0" : : "r"(v)); }
#endif

__attribute__((optimize("O0"), optnone)) static int differ(double a, double b) {
  rounding(0);
  double x = a / b;
  rounding(1);
  double y = a / b;
  return y > x;
}

__attribute__((optimize("O2"))) int main(void) {
  if (differ(1, 3) != 1)
    return 1;
  printf("OK\n");
  return 0;
}
