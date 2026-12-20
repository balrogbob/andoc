// __int128 is passed as a pointer to a copy and returned in xmm0 (as mingw
// gcc does); andoc's own __int128 division and conversions call the runtime
// helpers (__divti3, __fixdfti, __floattidf, ...) with that convention.
#include "common.h"
typedef __int128 i128;
typedef unsigned __int128 u128;

static void show128(const char *tag, i128 v) {
  printf("%s %016llx%016llx\n", tag, (u64)((u128)v >> 64), (u64)v);
}

#ifdef ABI_CALLEE
i128 add128(i128 a, int k, i128 b) { show128("add a", a); show128("add b", b); return a + b + k; }
i128 mul128(double d, i128 a, float f, i128 b, i128 c) {
  printf("mul %.17g %.9g\n", d, f);
  return a * b - c;
}
u128 divmod(u128 a, u128 b, i128 c, i128 d) {
  show128("q", (i128)(a / b));
  show128("r", (i128)(a % b));
  show128("sq", c / d);
  show128("sr", c % d);
  return a / b + (u128)(c % d);
}
double to_d(i128 a, u128 b) { return (double)a + (double)b; }
i128 from_d(double d, float f) { return (i128)d + (i128)f; }
u128 ufrom_d(double d) { return (u128)d; }
i128 v128(int n, ...) {
  va_list ap;
  va_start(ap, n);
  i128 s = 0;
  for (int i = 0; i < n; i++)
    s += va_arg(ap, i128);
  va_end(ap);
  return s;
}
#else
i128 add128(i128, int, i128);
i128 mul128(double, i128, float, i128, i128);
u128 divmod(u128, u128, i128, i128);
double to_d(i128, u128);
i128 from_d(double, float);
u128 ufrom_d(double);
i128 v128(int, ...);

int main(void) {
  i128 a = ((i128)0x0123456789abcdefll << 64) | 0xfedcba9876543210ull;
  i128 b = -((i128)77 << 70);
  show128("add", add128(a, 5, b));
  show128("mul", mul128(2.5, a, -1.5f, (i128)12345, b));
  show128("divmod", (i128)divmod((u128)a * 3, (u128)0x1234567, b, (i128)-99999));
  printf("to_d %.17g\n", to_d(b, (u128)a));
  show128("from_d", from_d(-1.5e30, 3e10f));
  show128("ufrom_d", (i128)ufrom_d(3.0e38));
  show128("v128", v128(3, a, b, (i128)-1));
  return 0;
}
#endif
