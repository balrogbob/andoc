#include <limits.h>
#include <stdbit.h>
#include <stdio.h>
/* Digit separators in wb constants; the macros and generic functions that
 * take bit-precise types. */
#define S(...) #__VA_ARGS__
static_assert(BITINT_MAXWIDTH == 65535);
static_assert(1'000'000wb == 1000000);
static_assert(0xFFFF'FFFF'FFFF'FFFFuwb == 0xffffffffffffffffu);
static_assert(0b1111'0000uwb == 0xf0);
static_assert(0'17wb == 15);
static_assert(1'0wbu == 10);
static_assert(1'0UWB == 10);
static_assert(_Generic(1'5wb, _BitInt(5): 1, default: 0));
static_assert(_Generic(0x1'0000'0000'0000'0000uwb, unsigned _BitInt(65): 1, default: 0));
static_assert(340'282'366'920'938'463'463'374'607'431'768'211'456uwb == (unsigned _BitInt(140))1 << 128);
static_assert(0x1'b == 27 && 0xb'b == 187);
#if 1'000wb != 1000 || 0xFFFF'FFFF'FFFF'FFFFuwb != 0xffffffffffffffff
#error
#endif
static_assert(sizeof S(1'0wb) == 6);
int main(void) {
  unsigned _BitInt(8) a = 1; unsigned _BitInt(16) b = 2; unsigned _BitInt(32) c = 4; unsigned _BitInt(64) d = 8;
  if (stdc_leading_zeros(a) != 7 || stdc_leading_zeros(b) != 14 || stdc_leading_zeros(c) != 29 || stdc_leading_zeros(d) != 60) return 1;
  static_assert(_Generic(stdc_bit_floor(a), unsigned _BitInt(8): 1, default: 0));
  static_assert(_Generic(stdc_bit_ceil(d), unsigned _BitInt(64): 1, default: 0));
  printf("OK\n");
  return 0;
}
