// __builtin_clzg, __builtin_ctzg and __builtin_popcountg for every width.
#include <stdio.h>

static int fails, evals;
#define CHECK(c) ((c) ? (void)0 : (void)(printf("line %d: %s\n", __LINE__, #c), fails++))
static int zero(void) { return evals++, -7; }

#define EACH_BIT(T, W)                                                        \
  do {                                                                        \
    CHECK(__builtin_clzg((T)0, -1) == -1 && __builtin_ctzg((T)0, W) == W);     \
    CHECK(__builtin_popcountg((T)0) == 0 && __builtin_popcountg((T)-1) == W);  \
    for (int i = 0; i < W; i++) {                                             \
      T one = (T)((T)1 << i), up = (T)((T)-1 << i);                           \
      if (__builtin_clzg(one, 999) != W - 1 - i || __builtin_ctzg(up) != i || \
          __builtin_clzg((T)(one | 1)) != W - 1 - i || __builtin_popcountg(up) != W - i) { \
        printf("%s bit %d\n", #T, i);                                         \
        fails++;                                                              \
      }                                                                       \
    }                                                                         \
  } while (0)

int main(void) {
  EACH_BIT(unsigned char, 8);
  EACH_BIT(unsigned short, 16);
  EACH_BIT(unsigned int, 32);
  EACH_BIT(unsigned long long, 64);
#ifdef __SIZEOF_INT128__
  EACH_BIT(unsigned __int128, 128);
#endif
#ifdef __BITINT_MAXWIDTH__
  EACH_BIT(unsigned _BitInt(5), 5);
  EACH_BIT(unsigned _BitInt(63), 63);
  EACH_BIT(unsigned _BitInt(65), 65);
  EACH_BIT(unsigned _BitInt(200), 200);
#endif
  unsigned n = 4;
  CHECK(__builtin_clzg(n++, zero()) == 29 && n == 5 && evals == 1);   // both evaluated, once
  CHECK(__builtin_ctzg(n - 5, zero()) == -7 && evals == 2);
  if (!fails)
    printf("OK\n");
  return fails != 0;
}
