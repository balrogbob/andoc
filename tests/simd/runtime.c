/* runtime.c - calls each test function in two versions, one compiled with the
   headers of gcc and one with those under test, and compares what they write.

   A row of input has SLOTS places of 32 bytes. What a place gets depends on a
   letter: see fill(). */
#include "runtime.h"
#include <stdio.h>
#include <string.h>

extern const Tables tables[];

static unsigned long long state = 0x9e3779b97f4a7c15ull;

static unsigned long long rnd(void) {
  state ^= state << 13;
  state ^= state >> 7;
  state ^= state << 17;
  return state * 0x2545f4914f6cdd1dull;
}

static const unsigned f32s[] = {
  0, 0x80000000, 0x3f800000, 0xbf800000, 0x3f000000, 0xbf000000, 0x3fc00000, 0x40200000,
  0xc0200000, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00001, 0x00000001, 0x80000001,
  0x007fffff, 0x00800000, 0x7f7fffff, 0xff7fffff, 0x4f000000, 0xcf000000, 0x4effffff,
  0x4f800000, 0x5f000000, 0xdf000000, 0x5effffff, 0x46fffe00, 0x47000000, 0xc7000100,
  0x477fff00, 0x42fe0000, 0x42ff0000, 0xc3000000, 0x437f8000, 0x4b800000, 0x7fa00000,
  0x33800000, 0x387fc000, 0x477fefff, 0x477ff000,
};
static const unsigned long long f64s[] = {
  0, 0x8000000000000000, 0x3ff0000000000000, 0xbff0000000000000, 0x3fe0000000000000,
  0xbfe0000000000000, 0x3ff8000000000000, 0x4004000000000000, 0xc004000000000000,
  0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000, 0xfff8000000000001, 1,
  0x8000000000000001, 0x000fffffffffffff, 0x0010000000000000, 0x7fefffffffffffff,
  0x41dfffffffc00000, 0x41dfffffffe00000, 0x41e0000000000000, 0xc1e0000000000000,
  0xc1e0000000200000, 0x43e0000000000000, 0xc3e0000000000000, 0x43dfffffffffffff,
  0x36a0000000000000, 0x47efffffe0000000, 0x47effffff0000000, 0x380fffffffffffff,
  0x3690000000000000, 0x7ff4000000000000, 0x41efffffffe00000, 0x43f0000000000000,
};
static const unsigned short f16s[] = {
  0, 0x8000, 0x3c00, 0xbc00, 0x3800, 0x3e00, 0x4100, 0x7c00, 0xfc00, 0x7e00, 0xfe01, 0x7d00,
  1, 0x8001, 0x03ff, 0x0400, 0x7bff, 0xfbff, 0x7800, 0xf800,
};

static unsigned long long special(int bits) {
  unsigned long long top = 1ull << (bits - 1), all = top | (top - 1), v;
  switch (rnd() % 12) {
  case 0: v = 0; break;
  case 1: v = 1; break;
  case 2: v = all; break;
  case 3: v = top; break;
  case 4: v = top - 1; break;
  case 5: v = top + 1; break;
  case 6: v = all - 1; break;
  case 7: v = rnd() % (bits + 3); break;
  case 8: v = all >> bits / 2; break;
  case 9: v = (all >> bits / 2) + 1; break;
  case 10: v = 0 - (1ull << bits / 2) / 2; break;
  default: v = rnd(); break;
  }
  return v & all;
}

/* Integers of one width, special ones or random bits. */
static void ints(unsigned char *p, int len) {
  int bits = 8 << rnd() % 4, plain = rnd() % 4 == 0, few = rnd() % 4 == 0;
  for (int i = 0; i < len; i += bits / 8) {
    unsigned long long v = plain ? rnd() : special(bits);
    if (few && i && rnd() % 2)
      memcpy(&v, p, 8);
    memcpy(p + i, &v, bits / 8);
  }
}

static void f32(unsigned char *p) {
  unsigned v = f32s[rnd() % (sizeof f32s / sizeof *f32s)];
  float f;
  switch (rnd() % 4) {
  case 0: v = (unsigned)rnd(); break;
  case 1: f = (float)((int)(rnd() % 4001) - 2000) / 16; memcpy(&v, &f, 4); break;
  }
  memcpy(p, &v, 4);
}

static void f64(unsigned char *p) {
  unsigned long long v = f64s[rnd() % (sizeof f64s / sizeof *f64s)];
  double f;
  switch (rnd() % 4) {
  case 0: v = rnd(); break;
  case 1: f = (double)((int)(rnd() % 4001) - 2000) / 16; memcpy(&v, &f, 8); break;
  }
  memcpy(p, &v, 8);
}

/* i: integers, f: float, d: double, h: half, n: a shift count (one number of
   64 bits, mostly below 70), b: small counts in lanes of 8 bits, w, l, q the same
   in lanes of 16, 32 and 64 bits, t: text (few different letters, some zeros),
   e: a length from -20 to 20. */
static void fill(unsigned char *p, char kind) {
  long long v;
  switch (kind) {
  case 'f':
    for (int i = 0; i < 32; i += 4)
      f32(p + i);
    break;
  case 'd':
    for (int i = 0; i < 32; i += 8)
      f64(p + i);
    break;
  case 'h':
    for (int i = 0; i < 32; i += 2) {
      unsigned short h = rnd() % 2 ? (unsigned short)rnd() : f16s[rnd() % (sizeof f16s / 2)];
      memcpy(p + i, &h, 2);
    }
    break;
  case 'n':
    ints(p, 32);
    v = (long long)(rnd() % 74) - 3;
    if (rnd() % 8)
      memcpy(p, &v, 8);
    break;
  case 'b': case 'w': case 'l': case 'q': {
    int size = kind == 'b' ? 1 : kind == 'w' ? 2 : kind == 'l' ? 4 : 8;
    ints(p, 32);
    for (int i = 0; i < 32; i += size) {
      v = (long long)(rnd() % (size * 20)) - size * 10;
      if (rnd() % 8)
        memcpy(p + i, &v, size);
    }
    break;
  }
  case 't': {
    int wide = rnd() % 2, zeros = rnd() % 2 ? 12 : 400;
    for (int i = 0; i < 32; i++)
      p[i] = rnd() % zeros == 0 || (wide && i % 2) ? 0 : (unsigned char)("abcd\x80\xff"[rnd() % 6]);
    break;
  }
  case 'e':
    ints(p, 32);
    v = (long long)(rnd() % 41) - 20;
    memcpy(p, &v, 8);
    break;
  default: ints(p, 32); break;
  }
}

static int is_nan(const unsigned char *p, int size) {
  unsigned long long v = 0;
  memcpy(&v, p, size);
  return size == 2   ? (v & 0x7fff) > 0x7c00
         : size == 4 ? (v & 0x7fffffff) > 0x7f800000
                     : (v & 0x7fffffffffffffffull) > 0x7ff0000000000000ull;
}

/* nan is the size of the elements for which every NaN is as good as another. */
static int same(const unsigned char *a, const unsigned char *b, int nan) {
  if (!memcmp(a, b, OUT_SIZE))
    return 1;
  if (!nan)
    return 0;
  for (int i = 0; i < OUT_SIZE; i += nan)
    if (memcmp(a + i, b + i, nan) && !(is_nan(a + i, nan) && is_nan(b + i, nan)))
      return 0;
  return 1;
}

static void dump(const char *what, const unsigned char *p, int n) {
  printf("    %-5s", what);
  for (int i = 0; i < n; i++)
    printf("%s%02x", i % 4 == 0 ? " " : "", p[i]);
  printf("\n");
}

static __attribute__((aligned(64))) unsigned char in[SLOTS * 32], want[OUT_SIZE], got[OUT_SIZE];

int main(void) {
  long rows = 0;
  int tests = 0, bad = 0;
  for (int t = 0; tables[t].ref; t++)
    for (const Test *r = tables[t].ref, *n = tables[t].test; r->name; r++, n++) {
      int fails = 0;
      tests++;
      for (unsigned row = 0; row < (unsigned)r->rows; row++, rows++) {
        for (int i = 0; r->kinds[i]; i++)
          fill(in + 32 * i, r->kinds[i]);
        memset(want, 0xa5, OUT_SIZE);
        memset(got, 0xa5, OUT_SIZE);
        r->fn(in, want, row);
        n->fn(in, got, row);
        if (same(want, got, r->nan))
          continue;
        if (!fails++) {
          printf("FAIL %s, row %u\n", r->name, row);
          for (int i = 0; r->kinds[i]; i++)
            dump(i ? "" : "in", in + 32 * i, 32);
          int len = OUT_SIZE;
          while (len > 16 && want[len - 1] == 0xa5 && got[len - 1] == 0xa5)
            len--;
          dump("want", want, len);
          dump("got", got, len);
          fflush(stdout);
        }
      }
      if (fails) {
        printf("    %d of %d rows differ\n", fails, r->rows);
        bad++;
      }
    }
  printf("%d tests, %ld rows, %d failed\n", tests, rows, bad);
  return bad != 0;
}
