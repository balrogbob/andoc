/* xtest.h - shared by the BX extension tests (ext.c, render.c): checks,
 * extension lookup and raw images on top of xproto.h. */
#ifndef BX_XTEST_H
#define BX_XTEST_H
#include "xproto.h"

static int npass, nfail, is_bx;

#define CHECK(name, cond, ...)                 \
  do {                                         \
    if (cond) {                                \
      npass++;                                 \
      printf("ok %s\n", name);                 \
    } else {                                   \
      nfail++;                                 \
      printf("FAIL %s: ", name);               \
      printf(__VA_ARGS__);                     \
      printf("\n");                            \
    }                                          \
  } while (0)

typedef struct xext {
  uint8_t op, event, error;
} xext;

static inline int xt_ext(xc *c, const char *name, xext *e) {
  size_t n = strlen(name);
  rq_begin(c, 98, 0);
  rq16(c, (uint32_t)n);
  rq16(c, 0);
  rqbytes(c, name, n);
  unsigned char *r = xc_reply(c, rq_send(c));
  int ok = r && r[8];
  if (ok) {
    e->op = r[9];
    e->event = r[10];
    e->error = r[11];
  }
  free(r);
  return ok;
}

/* the error for request seq (0 = none), dropping it */
static inline int xt_err(xc *c, uint16_t seq) {
  xerr e;
  xc_sync(c);
  return xc_take_error(c, seq, &e) ? e.code : 0;
}

/* no errors queued; prints and drops those there are */
static inline int xt_clean(xc *c) {
  xerr e;
  int n = 0;
  xc_sync(c);
  while (xc_take_error(c, 0, &e)) {
    printf("  error %d bad %x major %d minor %d\n", e.code, e.bad, e.major, e.minor);
    n++;
  }
  return n == 0;
}

static inline uint32_t xt_pixmap(xc *c, int depth, int w, int h) {
  uint32_t p = xc_id(c);
  rq_begin(c, 53, (uint8_t)depth);
  rq32(c, p);
  rq32(c, c->root);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq_send(c);
  return p;
}

/* a pixmap filled with one pixel value */
static inline void xt_fill(xc *c, uint32_t d, uint32_t pixel, int x, int y, int w, int h) {
  uint32_t gc = xc_id(c);
  uint32_t v[] = {pixel};
  xc_create_gc(c, gc, d, 4, v);
  rq_begin(c, 70, 0);
  rq32(c, d);
  rq32(c, gc);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq_send(c);
  xc_simple(c, 60, gc);
}

/* a 32 bpp ZPixmap image into d (of depth 24 or 32) */
static inline void xt_put(xc *c, uint32_t d, int depth, const uint32_t *px, int w, int h) {
  uint32_t gc = xc_id(c);
  xc_create_gc(c, gc, d, 0, NULL);
  rq_begin(c, 72, 2);
  rq32(c, d);
  rq32(c, gc);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq32(c, 0);
  rq8(c, 0);
  rq8(c, (uint32_t)depth);
  rq16(c, 0);
  rqbytes(c, px, (size_t)w * h * 4);   /* little-endian host, LSBFirst server */
  rq_send(c);
  xc_simple(c, 60, gc);
}

/* GetImage ZPixmap: the pixel values, whatever the depth (malloc'd) */
static inline uint32_t *xt_get(xc *c, uint32_t d, int x, int y, int w, int h) {
  rq_begin(c, 73, 2);
  rq32(c, d);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq32(c, 0xffffffffu);
  unsigned char *r = xc_reply(c, rq_send(c));
  if (!r)
    return NULL;
  uint32_t *px = calloc((size_t)w * h + 1, 4);
  int depth = r[1], bpp = depth == 1 ? 1 : depth <= 8 ? 8 : 32;
  size_t rs = ((size_t)w * bpp + 31) / 32 * 4;
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      const unsigned char *p = r + 32 + rs * j;
      uint32_t v = bpp == 1 ? p[i >> 3] >> (i & 7) & 1 : bpp == 8 ? p[i] : 0;
      if (bpp == 32) {
        p += 4 * i;
        v = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        if (depth == 24)
          v &= 0xffffff;
      }
      px[j * w + i] = v;
    }
  free(r);
  return px;
}

#endif
