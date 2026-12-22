/* char8.c - mbrtoc8 and c8rtomb where the multibyte encoding of <uchar.h> is
 * UTF-8 (Bionic, ucrt, the POSIX layer), so that both are checked copies.
 *
 * An mbstate_t has at least 8 bytes there and is all zero initially. */
#include "c23.h"

typedef struct {
  unsigned char seq[4];   /* a partial character, or one being delivered */
  unsigned char have;     /* bytes in seq */
  unsigned char need;     /* length of the character */
  unsigned char given;    /* bytes delivered by mbrtoc8, when complete */
  unsigned char pad;
} state;

/* The length of the character that starts with c, or 0. */
static unsigned length(unsigned char c) {
  return c < 0x80 ? 1 : c < 0xc2 ? 0 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : c < 0xf5 ? 4 : 0;
}

/* Whether c may follow the first have bytes of a character. */
static int follows(const state *st, unsigned char c) {
  if (c < 0x80 || c > 0xbf)
    return 0;
  if (st->have == 1)
    switch (st->seq[0]) {
    case 0xe0: return c >= 0xa0;
    case 0xed: return c <= 0x9f;
    case 0xf0: return c >= 0x90;
    case 0xf4: return c <= 0x8f;
    }
  return 1;
}

static size_t bad(state *st) {
  *st = (state){0};
  RT_ERRNO = RT_EILSEQ;
  return (size_t)-1;
}

size_t mbrtoc8(unsigned char *restrict pc8, const char *restrict s, size_t n, void *restrict ps) {
  static state internal;
  state *st = ps ? ps : &internal;
  if (st->given) {
    if (pc8)
      *pc8 = st->seq[st->given];
    if (++st->given == st->need)
      *st = (state){0};
    return (size_t)-3;
  }
  if (!s) {
    pc8 = NULL;
    s = "";
    n = 1;
  }
  size_t used = 0;
  while (used < n) {
    unsigned char c = (unsigned char)s[used++];
    if (st->have == 0) {
      st->need = (unsigned char)length(c);
      if (!st->need)
        return bad(st);
    } else if (!follows(st, c)) {
      return bad(st);
    }
    st->seq[st->have++] = c;
    if (st->have == st->need) {
      unsigned char first = st->seq[0];
      if (pc8)
        *pc8 = first;
      if (st->need == 1)
        *st = (state){0};
      else
        st->given = 1;
      return first ? used : 0;
    }
  }
  return (size_t)-2;
}

size_t c8rtomb(char *restrict s, unsigned char c8, void *restrict ps) {
  static state internal;
  state *st = ps ? ps : &internal;
  char buf[4];
  if (!s) {
    s = buf;
    c8 = 0;
    *st = (state){0};
  }
  if (st->have == 0) {
    st->need = (unsigned char)length(c8);
    if (!st->need)
      return bad(st);
  } else if (!follows(st, c8)) {
    return bad(st);
  }
  st->seq[st->have++] = c8;
  if (st->have < st->need)
    return 0;
  size_t len = st->need;
  for (size_t i = 0; i < len; i++)
    s[i] = (char)st->seq[i];
  *st = (state){0};
  return len;
}
