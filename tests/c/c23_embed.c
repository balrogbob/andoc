/* #embed (C23 6.10.4): c23_embed.dat has 58 bytes. */
#include "test.h"

#define DATA "c23_embed.dat"
static const unsigned char all[] = {
#embed "c23_embed.dat"
};
static_assert(sizeof(all) == 58);

#if __has_embed(DATA) != __STDC_EMBED_FOUND__ || __has_embed("no/such") != __STDC_EMBED_NOT_FOUND__
#error
#endif
#if __has_embed(DATA limit(0)) != __STDC_EMBED_EMPTY__
#error
#endif
#if __has_embed(DATA vendor::unknown(1)) != __STDC_EMBED_NOT_FOUND__
#error
#endif

static const char text[] = {
#embed DATA limit(5) suffix(, 0)
};
static const int mixed[70] = {
  1000, 2000,
#embed DATA prefix(3000,) suffix(, 4000)
  , 5000, [2] = 7
};
static const int empty[] = {
#embed DATA limit(0) if_empty(1, 2, 3) prefix(no) suffix(no)
};
static struct { short a; unsigned char b[60]; int c; } rec = {
  -1, {
#embed DATA __limit__(8 * 4)
  }, 9
};
static const unsigned char grid[][10] = {
#embed DATA
};
static const float fl[] = {
#embed DATA limit(40)
};
constexpr unsigned char ce[] = {
#embed DATA
};
static_assert(ce[0] == 'A' && ce[17] == 0 && ce[18] == 255 && ce[57] == '\n');

static int count(int n, ...) {
  __builtin_va_list ap;
  int s = 0;
  __builtin_va_start(ap, n);
  for (int i = 0; i < n; i++)
    s += __builtin_va_arg(ap, int);
  __builtin_va_end(ap);
  return s;
}

int main(void) {
  ASSERT(0, memcmp(all, "AndoC embed test\n\0\377\200 0123456789", 31));
  ASSERT('\n', all[57]);
  ASSERT_STR("AndoC", text);
  ASSERT(1000, mixed[0]);
  ASSERT(7, mixed[2]);
  ASSERT('A', mixed[3]);
  ASSERT(200, mixed[22 - 0] + 72);
  ASSERT('\n', mixed[60]);
  ASSERT(4000, mixed[61]);
  ASSERT(5000, mixed[62]);
  ASSERT(0, mixed[63]);
  ASSERT(12, sizeof(empty));
  ASSERT(-1, rec.a);
  ASSERT('A', rec.b[0]);
  ASSERT('9' - 0, rec.b[30]);
  ASSERT(0, rec.b[32]);
  ASSERT(9, rec.c);
  ASSERT(60, sizeof(grid));
  ASSERT(all[25], grid[2][5]);
  ASSERT(0, grid[5][9]);
  ASSERT_DBL(255, fl[18]);
  unsigned char local[] = {
#embed DATA
  };
  ASSERT(0, memcmp(local, all, 58));
  ASSERT('A' + 'n' + 'd', count(3,
#embed DATA limit(3)
  ));
  long s = 0;
  for (unsigned i = 0; i < sizeof(all); i++)
    s += all[i];
  ASSERT(s, count(58,
#embed DATA
  ));
  printf("OK\n");
  return 0;
}
