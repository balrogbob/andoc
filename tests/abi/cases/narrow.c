// gcc-opt: -O2
// char and short arguments and results in registers and on the stack. AAPCS64
// leaves the bits above them unspecified, and gcc -O2 does leave them dirty.
#include "../common.h"
int regs(short a, unsigned short b, signed char c, unsigned char d, char e);
int stack(int a, int b, int c, int d, int e, int f, int g, int h, short i, unsigned char j,
          signed char k, unsigned short l);
short rs(int x);
unsigned char ruc(int x);
#ifdef ABI_CALLEE
int regs(short a, unsigned short b, signed char c, unsigned char d, char e) {
  return a + 2 * b + 4 * c + 8 * d + 16 * (e & 127) + (a < c) + (b < d);
}
int stack(int a, int b, int c, int d, int e, int f, int g, int h, short i, unsigned char j,
          signed char k, unsigned short l) {
  return a + b + c + d + e + f + g + h + i + 2 * j + 4 * k + 8 * l;
}
short rs(int x) { return x * 3; }
unsigned char ruc(int x) { return x * 5; }
#else
int main(void) {
  for (int i = 0, x = 0x12345678; i < 20; i++, x = x * 1103515245 + 12345) {
    printf("%d\n", regs(x, x, x, x, x));
    printf("%d\n", stack(1, 2, 3, 4, 5, 6, 7, 8, x, x, x, x));
    printf("%d %d\n", rs(x) + 1, ruc(x) + 1);
  }
  return 0;
}
#endif
