// Instructions with an operand that they cannot have, where a constant
// condition keeps them from running: no error. And builtins of <math.h>.
#include <stdio.h>
#include <math.h>
typedef unsigned char V __attribute__((vector_size(16)));
#if defined(__x86_64__)
#define SHIFT(a, n) __builtin_andoc_insn(V, "pslldq %2, %0", a, n)
#define BAD 256
#else
#define SHIFT(a, n) __builtin_andoc_insn(V, "ext %0.16b, %1.16b, %2.16b, #%3", (V){0}, a, 16 - (n))
#define BAD 0
#endif
#define LEFT(a, n) ((n) <= 0 ? (a) : (n) > 15 ? (V){0} : SHIFT(a, n))
#if __has_builtin(__builtin_andoc_insn)
static int f(V v) {
  int r = 0;
  if (BAD > 1000)
    r = SHIFT(v, BAD)[1];
  if (BAD < 1000)
    r += 5;
  else
    r = SHIFT(v, BAD)[1];
  r += (BAD > 1000 && SHIFT(v, BAD)[2]) || BAD < 1000 || SHIFT(v, BAD)[2];
  return r;
}
#endif
int main(void) {
  volatile double x = 1.5, y = 2;
#if __has_builtin(__builtin_andoc_insn)
  V v = {1, 2, 3}, a = LEFT(v, 0), b = LEFT(v, BAD), c = LEFT(v, 1);
  if (a[1] != 2 || b[1] != (BAD ? 0 : 2) || c[1] != 1 || c[3] != 3 || f(v) != 6)
    return 1;
#endif
  if (__builtin_nextafter(1.0, 2.0) <= 1 || __builtin_nextafterf(1, 0) >= 1 || __builtin_floor(-x) != -2 ||
      __builtin_fmaxf(x, y) != 2 || __builtin_pow(y, 3) != 8 || __builtin_fma(x, y, 1) != 4)
    return 2;
#if __LDBL_MANT_DIG__ != 53      // the Windows test links the ceill of mingw, whose long double is another type
  if (__builtin_ceill(x) != 2)
    return 3;
#endif
  puts("OK");
  return 0;
}
