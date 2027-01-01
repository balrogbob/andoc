/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_image.c - BX: PNG for the clipboard bridge.
 *
 * X programs exchange images as image/png, Windows programs as DIBs. Written
 * from the PNG specification (ISO/IEC 15948) and RFC 1950/1951: a decoder for
 * every colour type, depth and interlacing, and an encoder for 8-bit RGB and
 * RGBA with per-row filters and fixed Huffman codes. Pixels are 0xAARRGGBB,
 * alpha not premultiplied. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

#define MAX_PIXELS (1u << 28)

static uint32_t be32(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void put_be32(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)(v >> 24);
  p[1] = (unsigned char)(v >> 16);
  p[2] = (unsigned char)(v >> 8);
  p[3] = (unsigned char)v;
}

/* length and distance codes (RFC 1951, 3.2.5) */
static const uint16_t len_base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t dist_base[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                       193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

/* ---- inflate ---- */

typedef struct bits {
  const unsigned char *p, *end;
  uint32_t acc;
  int n, over;
} bits;

static uint32_t take(bits *b, int n) {
  while (b->n < n) {
    if (b->p < b->end)
      b->acc |= (uint32_t)*b->p++ << b->n;
    else
      b->over++;
    b->n += 8;
  }
  uint32_t v = b->acc & ((1u << n) - 1);
  b->acc >>= n;
  b->n -= n;
  return v;
}

/* canonical code: how many codes of each length, and the symbols in order */
typedef struct huff {
  uint16_t count[16], sym[288];
} huff;

static int huff_make(huff *h, const uint8_t *len, int n) {
  uint16_t at[16];
  memset(h->count, 0, sizeof h->count);
  for (int i = 0; i < n; i++)
    h->count[len[i]]++;
  h->count[0] = 0;
  int left = 1;
  for (int i = 1; i < 16; i++) {
    left = left * 2 - h->count[i];
    if (left < 0)
      return -1;   /* more codes than there are */
  }
  at[1] = 0;
  for (int i = 1; i < 15; i++)
    at[i + 1] = (uint16_t)(at[i] + h->count[i]);
  for (int i = 0; i < n; i++)
    if (len[i])
      h->sym[at[len[i]]++] = (uint16_t)i;
  return 0;
}

static int huff_get(bits *b, const huff *h) {
  int code = 0, first = 0, index = 0;
  for (int l = 1; l < 16; l++) {
    code |= (int)take(b, 1);
    int c = h->count[l];
    if (code - first < c)
      return h->sym[index + code - first];
    index += c;
    first = (first + c) << 1;
    code <<= 1;
  }
  return -1;
}

/* a zlib stream into out (exactly up to cap bytes); the bytes made, or -1 */
static long inflate(const unsigned char *in, size_t n, unsigned char *out, size_t cap) {
  if (n < 2 || (in[0] & 15) != 8 || (in[0] << 8 | in[1]) % 31 || (in[1] & 32))
    return -1;
  bits b = {in + 2, in + n, 0, 0, 0};
  size_t o = 0;
  int last;
  do {
    last = (int)take(&b, 1);
    int type = (int)take(&b, 2);
    if (type == 3)
      return -1;
    if (type == 0) {
      take(&b, b.n & 7);
      uint32_t l = take(&b, 16), nl = take(&b, 16);
      if ((l ^ nl) != 0xffff)
        return -1;
      while (l--) {
        uint32_t v = take(&b, 8);
        if (o >= cap || b.over)
          return b.over ? -1 : (long)o;
        out[o++] = (unsigned char)v;
      }
      continue;
    }
    huff lit, dist;
    uint8_t len[320];
    memset(len, 0, sizeof len);
    if (type == 1) {
      for (int i = 0; i < 288; i++)
        len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      huff_make(&lit, len, 288);
      memset(len, 5, 30);
      huff_make(&dist, len, 30);
    } else {
      static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
      int nl = (int)take(&b, 5) + 257, nd = (int)take(&b, 5) + 1, nc = (int)take(&b, 4) + 4;
      if (nl > 286 || nd > 30)
        return -1;
      for (int i = 0; i < nc; i++)
        len[order[i]] = (uint8_t)take(&b, 3);
      huff cl;
      if (huff_make(&cl, len, 19) < 0)
        return -1;
      memset(len, 0, sizeof len);
      for (int i = 0; i < nl + nd;) {
        int s = huff_get(&b, &cl);
        if (s < 0 || b.over)
          return -1;
        if (s < 16) {
          len[i++] = (uint8_t)s;
          continue;
        }
        int rep, v = 0;
        if (s == 16) {
          if (!i)
            return -1;
          v = len[i - 1];
          rep = 3 + (int)take(&b, 2);
        } else {
          rep = s == 17 ? 3 + (int)take(&b, 3) : 11 + (int)take(&b, 7);
        }
        if (i + rep > nl + nd)
          return -1;
        while (rep--)
          len[i++] = (uint8_t)v;
      }
      if (huff_make(&lit, len, nl) < 0 || huff_make(&dist, len + nl, nd) < 0)
        return -1;
    }
    for (;;) {
      int s = huff_get(&b, &lit);
      if (s < 0 || b.over > 4)
        return -1;
      if (s == 256)
        break;
      if (o >= cap)
        return (long)o;
      if (s < 256) {
        out[o++] = (unsigned char)s;
        continue;
      }
      s -= 257;
      if (s >= 29)
        return -1;
      size_t l = len_base[s] + take(&b, len_extra[s]);
      int d = huff_get(&b, &dist);
      if (d < 0 || d >= 30)
        return -1;
      size_t back = dist_base[d] + take(&b, dist_extra[d]);
      if (back > o)
        return -1;
      for (; l && o < cap; l--, o++)
        out[o] = out[o - back];
    }
  } while (!last);
  return (long)o;
}

/* ---- decoding ---- */

static int paeth(int a, int b, int c) {
  int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
  return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

typedef struct png {
  int w, h, depth, type;
  uint32_t pal[256];
  int npal, has_key;
  uint32_t key[3];
} png;

/* sample i of a row, unscaled */
static uint32_t sample(const unsigned char *row, long i, int depth) {
  if (depth == 8)
    return row[i];
  if (depth == 16)
    return (uint32_t)row[2 * i] << 8 | row[2 * i + 1];
  return row[i * depth / 8] >> (8 - depth - (int)(i * depth % 8)) & ((1u << depth) - 1);
}

static uint32_t pixel(const png *g, const unsigned char *row, int x) {
  static const uint8_t ch[7] = {1, 0, 3, 1, 2, 0, 4};
  uint32_t v[4];
  int n = ch[g->type];
  for (int i = 0; i < n; i++)
    v[i] = sample(row, (long)x * n + i, g->depth);
  if (g->type == 3)
    return v[0] < (uint32_t)g->npal ? g->pal[v[0]] : 0xff000000u;
  uint32_t a = 255, max = (1u << g->depth) - 1;
  if (g->has_key && v[0] == g->key[0] && (n < 3 || (v[1] == g->key[1] && v[2] == g->key[2])))
    a = 0;
  for (int i = 0; i < n; i++)
    v[i] = g->depth == 16 ? (v[i] * 255 + 32895) >> 16 : v[i] * 255 / max;
  if (g->type & 4)
    a = v[n - 1];
  return n < 3 ? a << 24 | v[0] * 0x010101u : a << 24 | v[0] << 16 | v[1] << 8 | v[2];
}

uint32_t *__bx_png_decode(const unsigned char *in, size_t n, int *pw, int *ph) {
  static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
  static const uint8_t ch[7] = {1, 0, 3, 1, 2, 0, 4};
  png g;
  int lace = 0;
  memset(&g, 0, sizeof g);
  if (n < 33 || memcmp(in, sig, 8))
    return NULL;
  unsigned char *z = malloc(n);   /* the IDAT chunks joined */
  size_t zn = 0;
  if (!z)
    return NULL;
  for (size_t at = 8; at + 12 <= n;) {
    size_t l = be32(in + at);
    const unsigned char *t = in + at + 4, *d = t + 4;
    if (l > n - at - 12)
      break;
    if (!memcmp(t, "IHDR", 4) && l >= 13) {
      g.w = (int)be32(d);
      g.h = (int)be32(d + 4);
      g.depth = d[8];
      g.type = d[9];
      lace = d[12];
    } else if (!memcmp(t, "PLTE", 4)) {
      g.npal = l / 3 > 256 ? 256 : (int)(l / 3);
      for (int i = 0; i < g.npal; i++)
        g.pal[i] = 0xff000000u | (uint32_t)d[3 * i] << 16 | (uint32_t)d[3 * i + 1] << 8 | d[3 * i + 2];
    } else if (!memcmp(t, "tRNS", 4)) {
      if (g.type == 3) {
        for (size_t i = 0; i < l && i < 256; i++)
          g.pal[i] = (g.pal[i] & 0xffffff) | (uint32_t)d[i] << 24;
      } else if (l >= (g.type == 2 ? 6u : 2u)) {
        g.has_key = 1;
        for (int i = 0; i < (g.type == 2 ? 3 : 1); i++)
          g.key[i] = (uint32_t)d[2 * i] << 8 | d[2 * i + 1];
      }
    } else if (!memcmp(t, "IDAT", 4)) {
      memcpy(z + zn, d, l);
      zn += l;
    } else if (!memcmp(t, "IEND", 4)) {
      break;
    }
    at += l + 12;
  }
  int dp = g.depth, ok = g.w > 0 && g.h > 0 && (uint64_t)g.w * (uint64_t)g.h <= MAX_PIXELS && lace <= 1;
  if (g.type == 0)
    ok = ok && (dp == 1 || dp == 2 || dp == 4 || dp == 8 || dp == 16);
  else if (g.type == 3)
    ok = ok && (dp == 1 || dp == 2 || dp == 4 || dp == 8);
  else
    ok = ok && (g.type == 2 || g.type == 4 || g.type == 6) && (dp == 8 || dp == 16);
  /* the passes: one, or Adam7's seven */
  static const uint8_t ax[7] = {0, 4, 0, 2, 0, 1, 0}, ay[7] = {0, 0, 4, 0, 2, 0, 1};
  static const uint8_t sx[7] = {8, 8, 4, 4, 2, 2, 1}, sy[7] = {8, 8, 8, 4, 4, 2, 2};
  size_t total = 0;
  int bits_px = ok ? dp * ch[g.type] : 0;
  int np = lace ? 7 : 1;
  for (int i = 0; ok && i < np; i++) {
    size_t w = lace ? (size_t)(g.w - ax[i] + sx[i] - 1) / sx[i] : (size_t)g.w;
    size_t h = lace ? (size_t)(g.h - ay[i] + sy[i] - 1) / sy[i] : (size_t)g.h;
    if (w && h)
      total += h * (1 + (w * (size_t)bits_px + 7) / 8);
  }
  unsigned char *raw = ok ? calloc(1, total + 1) : NULL;
  uint32_t *out = raw ? malloc((size_t)g.w * (size_t)g.h * 4) : NULL;
  if (!out || inflate(z, zn, raw, total) != (long)total) {
    free(z);
    free(raw);
    free(out);
    return NULL;
  }
  free(z);
  unsigned char *p = raw;
  size_t bpp = (size_t)(bits_px + 7) / 8;
  for (int i = 0; i < np; i++) {
    int w = lace ? (g.w - ax[i] + sx[i] - 1) / sx[i] : g.w, h = lace ? (g.h - ay[i] + sy[i] - 1) / sy[i] : g.h;
    if (w < 1 || h < 1)
      continue;
    size_t rb = ((size_t)w * (size_t)bits_px + 7) / 8;
    unsigned char *prev = NULL;
    for (int y = 0; y < h; y++, p += rb + 1) {
      unsigned char *r = p + 1;
      for (size_t k = 0; k < rb; k++) {
        int a = k >= bpp ? r[k - bpp] : 0, b = prev ? prev[k] : 0, c = prev && k >= bpp ? prev[k - bpp] : 0;
        int f = p[0] == 1 ? a : p[0] == 2 ? b : p[0] == 3 ? (a + b) / 2 : p[0] == 4 ? paeth(a, b, c) : 0;
        r[k] = (unsigned char)(r[k] + f);
      }
      prev = r;
      uint32_t *t = out + (size_t)(lace ? ay[i] + y * sy[i] : y) * (size_t)g.w;
      for (int x = 0; x < w; x++)
        t[lace ? ax[i] + x * sx[i] : x] = pixel(&g, r, x);
    }
  }
  free(raw);
  *pw = g.w;
  *ph = g.h;
  return out;
}

/* ---- encoding ---- */

typedef struct outbuf {
  unsigned char *d;
  size_t n, cap;
  uint32_t acc;
  int bits, bad;
} outbuf;

static void out_byte(outbuf *o, unsigned v) {
  if (o->n == o->cap) {
    size_t c = o->cap ? o->cap * 2 : 65536;
    unsigned char *d = realloc(o->d, c);
    if (!d) {
      o->bad = 1;
      return;
    }
    o->d = d;
    o->cap = c;
  }
  o->d[o->n++] = (unsigned char)v;
}
static void out_bits(outbuf *o, uint32_t v, int n) {
  o->acc |= v << o->bits;
  o->bits += n;
  while (o->bits >= 8) {
    out_byte(o, o->acc & 255);
    o->acc >>= 8;
    o->bits -= 8;
  }
}
static uint32_t reversed(uint32_t v, int n) {
  uint32_t r = 0;
  for (int i = 0; i < n; i++)
    r |= (v >> i & 1) << (n - 1 - i);
  return r;
}

static uint32_t crc_of(const unsigned char *p, size_t n) {
  static uint32_t tab[256];
  if (!tab[1])
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++)
        c = c & 1 ? 0xedb88320u ^ c >> 1 : c >> 1;
      tab[i] = c;
    }
  uint32_t c = 0xffffffffu;
  while (n--)
    c = tab[(c ^ *p++) & 255] ^ c >> 8;
  return ~c;
}

static void lit_code(int s, uint32_t *code, int *n) {
  if (s < 144)
    *code = reversed(0x30u + (uint32_t)s, *n = 8);
  else if (s < 256)
    *code = reversed(0x190u + (uint32_t)(s - 144), *n = 9);
  else if (s < 280)
    *code = reversed((uint32_t)(s - 256), *n = 7);
  else
    *code = reversed(0xc0u + (uint32_t)(s - 280), *n = 8);
}

/* one block with the fixed codes; matches found through a hash of 4 bytes */
static void deflate(outbuf *o, const unsigned char *in, size_t n) {
  enum { HBITS = 15 };
  uint32_t code[288];
  int nb[288];
  for (int i = 0; i < 288; i++)
    lit_code(i, &code[i], &nb[i]);
  size_t *head = calloc((size_t)1 << HBITS, sizeof *head);   /* position + 1 */
  out_byte(o, 0x78);
  out_byte(o, 0x01);
  out_bits(o, 1, 1);
  out_bits(o, 1, 2);
  for (size_t i = 0; i < n;) {
    size_t best = 0, back = 0;
    if (head && i + 4 <= n) {
      uint32_t v;
      memcpy(&v, in + i, 4);
      uint32_t k = v * 2654435761u >> (32 - HBITS);
      size_t at = head[k];
      head[k] = i + 1;
      if (at && i + 1 - at <= 32768) {
        const unsigned char *a = in + at - 1, *b = in + i;
        size_t max = n - i < 258 ? n - i : 258;
        while (best < max && a[best] == b[best])
          best++;
        back = i + 1 - at;
      }
    }
    if (best < 4) {
      out_bits(o, code[in[i]], nb[in[i]]);
      i++;
      continue;
    }
    int l = 28, d = 29;
    while (len_base[l] > best)
      l--;
    while (dist_base[d] > back)
      d--;
    out_bits(o, code[257 + l], nb[257 + l]);
    out_bits(o, (uint32_t)best - len_base[l], len_extra[l]);
    out_bits(o, reversed((uint32_t)d, 5), 5);
    out_bits(o, (uint32_t)back - dist_base[d], dist_extra[d]);
    i += best;
  }
  out_bits(o, code[256], nb[256]);
  out_bits(o, 0, 7);
  o->acc = 0;
  o->bits = 0;
  free(head);
  uint32_t a = 1, b = 0;
  for (size_t i = 0; i < n;) {
    size_t e = n - i > 5552 ? i + 5552 : n;
    for (; i < e; i++) {
      a += in[i];
      b += a;
    }
    a %= 65521;
    b %= 65521;
  }
  unsigned char t[4];
  put_be32(t, b << 16 | a);
  for (int i = 0; i < 4; i++)
    out_byte(o, t[i]);
}

static size_t chunk_start(outbuf *o, const char *type) {
  size_t at = o->n;
  for (int i = 0; i < 4; i++)
    out_byte(o, 0);
  for (int i = 0; i < 4; i++)
    out_byte(o, (unsigned char)type[i]);
  return at;
}
static void chunk_end(outbuf *o, size_t at) {
  if (o->bad)
    return;
  uint32_t l = (uint32_t)(o->n - at - 8), c = crc_of(o->d + at + 4, l + 4);
  put_be32(o->d + at, l);
  unsigned char t[4];
  put_be32(t, c);
  for (int i = 0; i < 4; i++)
    out_byte(o, t[i]);
}

unsigned char *__bx_png_encode(const uint32_t *argb, int w, int h, int alpha, size_t *len) {
  size_t bpp = alpha ? 4 : 3, rb = (size_t)w * bpp;
  if (w < 1 || h < 1 || (uint64_t)w * (uint64_t)h > MAX_PIXELS)
    return NULL;
  unsigned char *raw = malloc((rb + 1) * (size_t)h), *cur = malloc(rb * 2);
  if (!raw || !cur) {
    free(raw);
    free(cur);
    return NULL;
  }
  unsigned char *prev = cur + rb;
  memset(prev, 0, rb);
  for (int y = 0; y < h; y++) {
    const uint32_t *s = argb + (size_t)y * (size_t)w;
    for (int x = 0; x < w; x++) {
      unsigned char *q = cur + (size_t)x * bpp;
      q[0] = (unsigned char)(s[x] >> 16);
      q[1] = (unsigned char)(s[x] >> 8);
      q[2] = (unsigned char)s[x];
      if (alpha)
        q[3] = (unsigned char)(s[x] >> 24);
    }
    /* Sub or Up, whichever leaves smaller differences */
    unsigned long sub = 0, up = 0;
    for (size_t k = 0; k < rb; k++) {
      sub += (unsigned long)abs((signed char)(cur[k] - (k >= bpp ? cur[k - bpp] : 0)));
      up += (unsigned long)abs((signed char)(cur[k] - prev[k]));
    }
    unsigned char *t = raw + (rb + 1) * (size_t)y;
    t[0] = up <= sub ? 2 : 1;
    for (size_t k = 0; k < rb; k++)
      t[1 + k] = (unsigned char)(cur[k] - (t[0] == 2 ? prev[k] : k >= bpp ? cur[k - bpp] : 0));
    memcpy(prev, cur, rb);
  }
  free(cur);
  outbuf o;
  memset(&o, 0, sizeof o);
  static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
  for (int i = 0; i < 8; i++)
    out_byte(&o, sig[i]);
  unsigned char ih[13];
  put_be32(ih, (uint32_t)w);
  put_be32(ih + 4, (uint32_t)h);
  ih[8] = 8;
  ih[9] = alpha ? 6 : 2;
  ih[10] = ih[11] = ih[12] = 0;
  size_t at = chunk_start(&o, "IHDR");
  for (int i = 0; i < 13; i++)
    out_byte(&o, ih[i]);
  chunk_end(&o, at);
  at = chunk_start(&o, "IDAT");
  deflate(&o, raw, (rb + 1) * (size_t)h);
  chunk_end(&o, at);
  at = chunk_start(&o, "IEND");
  chunk_end(&o, at);
  free(raw);
  if (o.bad) {
    free(o.d);
    return NULL;
  }
  *len = o.n;
  return o.d;
}
