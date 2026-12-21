/* xproto.h - a tiny X11 protocol client for the BX tests.
 *
 * Talks the wire protocol directly (no Xlib), in either byte order, so the
 * same test program checks BX (built for x86_64-windows-posix, run under
 * Wine) and a reference server (built natively, run against Xvfb). Header
 * only: include it from one test program. */
#ifndef BX_XPROTO_H
#define BX_XPROTO_H

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

typedef struct xerr {
  uint8_t code, major;
  uint16_t minor, seq;
  uint32_t bad;
} xerr;

typedef struct xc {
  int fd;
  int msb;                 /* this connection speaks MSBFirst */
  uint16_t seq;            /* last request sent */
  uint32_t base, mask, next;
  uint32_t root, root_visual, cmap, white, black;
  uint8_t root_depth;
  uint16_t sw, sh;
  uint32_t max_req;        /* in 4-byte units */
  uint8_t min_kc, max_kc;
  uint8_t image_order;
  char vendor[128];
  unsigned char *setup;
  size_t setup_len;
  /* request being built */
  unsigned char *rq;
  size_t rqlen, rqcap;
  int rq_big;
  /* queued events and errors */
  unsigned char ev[512][32];
  int nev;
  xerr err[256];
  int nerr;
  int big;                 /* BIG-REQUESTS enabled */
  uint32_t big_max;
} xc;

static inline inline uint16_t x16(const xc *c, const unsigned char *p) {
  return c->msb ? (uint16_t)(p[0] << 8 | p[1]) : (uint16_t)(p[0] | p[1] << 8);
}
static inline inline uint32_t x32(const xc *c, const unsigned char *p) {
  return c->msb ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]
                : (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline inline void w16(const xc *c, unsigned char *p, uint32_t v) {
  if (c->msb) {
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
  } else {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
  }
}
static inline inline void w32(const xc *c, unsigned char *p, uint32_t v) {
  if (c->msb) {
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
  } else {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
  }
}

static inline int xc_write_all(xc *c, const unsigned char *p, size_t n) {
  while (n > 0) {
    ssize_t k = write(c->fd, p, n);
    if (k < 0 && errno == EINTR)
      continue;
    if (k <= 0)
      return -1;
    p += k;
    n -= (size_t)k;
  }
  return 0;
}

/* reads exactly n bytes; timeout_ms < 0 waits forever; -1 on EOF/error/timeout */
static inline int xc_read_all(xc *c, unsigned char *p, size_t n, int timeout_ms) {
  while (n > 0) {
    if (timeout_ms >= 0) {
      struct pollfd pf = {c->fd, POLLIN, 0};
      int r = poll(&pf, 1, timeout_ms);
      if (r < 0 && errno == EINTR)
        continue;
      if (r <= 0)
        return -1;
    }
    ssize_t k = read(c->fd, p, n);
    if (k < 0 && errno == EINTR)
      continue;
    if (k <= 0)
      return -1;
    p += k;
    n -= (size_t)k;
  }
  return 0;
}

static inline int xc_open(xc *c, int msb) {
  memset(c, 0, sizeof *c);
  c->fd = -1;
  c->msb = msb;
  const char *d = getenv("DISPLAY");
  int num = 0;
  if (d) {
    const char *colon = strrchr(d, ':');
    if (colon)
      num = atoi(colon + 1);
  }
  struct sockaddr_un sa;
  memset(&sa, 0, sizeof sa);
  sa.sun_family = AF_UNIX;
  snprintf(sa.sun_path, sizeof sa.sun_path, "/tmp/.X11-unix/X%d", num);
  c->fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (c->fd < 0)
    return -1;
  if (connect(c->fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
    close(c->fd);
    c->fd = -1;
    return -1;
  }
  unsigned char h[12];
  memset(h, 0, sizeof h);
  h[0] = msb ? 'B' : 'l';
  w16(c, h + 2, 11);
  w16(c, h + 4, 0);
  if (xc_write_all(c, h, 12) < 0)
    return -1;
  unsigned char s[8];
  if (xc_read_all(c, s, 8, 5000) < 0)
    return -1;
  size_t extra = (size_t)x16(c, s + 6) * 4;
  c->setup = malloc(8 + extra);
  if (!c->setup)
    return -1;
  memcpy(c->setup, s, 8);
  if (xc_read_all(c, c->setup + 8, extra, 5000) < 0)
    return -1;
  c->setup_len = 8 + extra;
  if (s[0] != 1)
    return -2;
  unsigned char *p = c->setup;
  c->base = x32(c, p + 12);
  c->mask = x32(c, p + 16);
  uint16_t vlen = x16(c, p + 24);
  c->max_req = x16(c, p + 26);
  uint8_t nformats = p[29];
  c->image_order = p[30];
  c->min_kc = p[34];
  c->max_kc = p[35];
  size_t vl = vlen < sizeof c->vendor - 1 ? vlen : sizeof c->vendor - 1;
  memcpy(c->vendor, p + 40, vl);
  c->vendor[vl] = 0;
  unsigned char *scr = p + 40 + ((vlen + 3u) & ~3u) + 8u * nformats;
  c->root = x32(c, scr);
  c->cmap = x32(c, scr + 4);
  c->white = x32(c, scr + 8);
  c->black = x32(c, scr + 12);
  c->sw = x16(c, scr + 20);
  c->sh = x16(c, scr + 22);
  c->root_visual = x32(c, scr + 32);
  c->root_depth = scr[38];
  return 0;
}

static inline void xc_close(xc *c) {
  if (c->fd >= 0)
    close(c->fd);
  c->fd = -1;
  free(c->setup);
  free(c->rq);
  c->setup = NULL;
  c->rq = NULL;
}

static inline uint32_t xc_id(xc *c) {
  uint32_t step = c->mask & (~c->mask + 1);
  return c->base | (c->next++ * step);
}

/* ---- building requests ---- */

static inline void rq_grow(xc *c, size_t n) {
  if (c->rqlen + n > c->rqcap) {
    size_t cap = c->rqcap ? c->rqcap * 2 : 1024;
    while (cap < c->rqlen + n)
      cap *= 2;
    c->rq = realloc(c->rq, cap);
    c->rqcap = cap;
  }
}
static inline void rq_begin(xc *c, uint8_t op, uint8_t data) {
  c->rqlen = 0;
  rq_grow(c, 4);
  c->rq[0] = op;
  c->rq[1] = data;
  c->rq[2] = c->rq[3] = 0;
  c->rqlen = 4;
}
static inline void rq8(xc *c, uint32_t v) {
  rq_grow(c, 1);
  c->rq[c->rqlen++] = (unsigned char)v;
}
static inline void rq16(xc *c, uint32_t v) {
  rq_grow(c, 2);
  w16(c, c->rq + c->rqlen, v);
  c->rqlen += 2;
}
static inline void rq32(xc *c, uint32_t v) {
  rq_grow(c, 4);
  w32(c, c->rq + c->rqlen, v);
  c->rqlen += 4;
}
static inline void rqbytes(xc *c, const void *p, size_t n) {
  rq_grow(c, n);
  memcpy(c->rq + c->rqlen, p, n);
  c->rqlen += n;
}
static inline void rqpad(xc *c) {
  while (c->rqlen % 4)
    rq8(c, 0);
}
/* sends the request; its length field from its size (BIG-REQUESTS form when
 * needed and enabled). Returns the sequence number. */
static inline uint16_t rq_send(xc *c) {
  rqpad(c);
  size_t words = c->rqlen / 4;
  if (words <= 65535) {
    w16(c, c->rq + 2, (uint32_t)words);
    xc_write_all(c, c->rq, c->rqlen);
  } else {
    unsigned char h[8];
    memcpy(h, c->rq, 4);
    w16(c, h + 2, 0);
    w32(c, h + 4, (uint32_t)words + 1);
    xc_write_all(c, h, 8);
    xc_write_all(c, c->rq + 4, c->rqlen - 4);
  }
  return ++c->seq;
}
/* sends raw bytes as a request (lengths as given) */
static inline uint16_t rq_raw(xc *c, const unsigned char *p, size_t n) {
  xc_write_all(c, p, n);
  return ++c->seq;
}

/* ---- reading ---- */

/* Reads one message; replies are returned in *reply (malloc'd, 32 + extra
 * bytes), events and errors are queued. Returns 1 reply, 0 event/error,
 * -1 EOF/timeout. */
static inline int xc_read_one(xc *c, unsigned char **reply, int timeout_ms) {
  unsigned char m[32];
  if (xc_read_all(c, m, 32, timeout_ms) < 0)
    return -1;
  if (m[0] == 1) {
    size_t extra = (size_t)x32(c, m + 4) * 4;
    unsigned char *r = malloc(32 + extra + 1);
    if (!r)
      return -1;
    memcpy(r, m, 32);
    if (extra && xc_read_all(c, r + 32, extra, 5000) < 0) {
      free(r);
      return -1;
    }
    *reply = r;
    return 1;
  }
  if (m[0] == 0) {
    if (c->nerr < 256) {
      xerr *e = &c->err[c->nerr++];
      e->code = m[1];
      e->seq = x16(c, m + 2);
      e->bad = x32(c, m + 4);
      e->minor = x16(c, m + 8);
      e->major = m[10];
    }
    return 0;
  }
  if (c->nev < 512)
    memcpy(c->ev[c->nev++], m, 32);
  return 0;
}

/* Waits for the reply to seq; NULL if an error came for it instead (it stays
 * queued) or on EOF. */
static inline unsigned char *xc_reply(xc *c, uint16_t seq) {
  for (;;) {
    for (int i = 0; i < c->nerr; i++)
      if (c->err[i].seq == seq)
        return NULL;
    unsigned char *r = NULL;
    int k = xc_read_one(c, &r, 10000);
    if (k < 0)
      return NULL;
    if (k == 1) {
      if (x16(c, r + 2) == seq)
        return r;
      free(r);
    }
  }
}

/* round trip (GetInputFocus): everything sent before has been processed */
static inline int xc_sync(xc *c) {
  rq_begin(c, 43, 0);
  uint16_t s = rq_send(c);
  unsigned char *r = xc_reply(c, s);
  if (!r)
    return -1;
  free(r);
  return 0;
}

/* takes the first queued error for seq (or any seq when seq == 0) */
static inline int xc_take_error(xc *c, uint16_t seq, xerr *out) {
  for (int i = 0; i < c->nerr; i++)
    if (seq == 0 || c->err[i].seq == seq) {
      if (out)
        *out = c->err[i];
      memmove(&c->err[i], &c->err[i + 1], sizeof(xerr) * (size_t)(c->nerr - i - 1));
      c->nerr--;
      return 1;
    }
  return 0;
}

/* takes the first queued event of type (0x7f-masked; 0 = any), waiting up
 * to timeout_ms for it */
static inline int xc_event(xc *c, int type, unsigned char out[32], int timeout_ms) {
  for (;;) {
    for (int i = 0; i < c->nev; i++)
      if (type == 0 || (c->ev[i][0] & 0x7f) == type) {
        memcpy(out, c->ev[i], 32);
        memmove(c->ev[i], c->ev[i + 1], 32 * (size_t)(c->nev - i - 1));
        c->nev--;
        return 1;
      }
    unsigned char *r = NULL;
    int k = xc_read_one(c, &r, timeout_ms);
    if (k < 0)
      return 0;
    free(r);
  }
}

static inline void xc_drop_events(xc *c) { c->nev = 0; }

/* ---- common requests ---- */

static inline uint32_t xc_intern(xc *c, const char *name, int only_if_exists) {
  size_t n = strlen(name);
  rq_begin(c, 16, (uint8_t)only_if_exists);
  rq16(c, (uint32_t)n);
  rq16(c, 0);
  rqbytes(c, name, n);
  unsigned char *r = xc_reply(c, rq_send(c));
  if (!r)
    return 0xffffffffu;
  uint32_t a = x32(c, r + 8);
  free(r);
  return a;
}

/* CreateWindow with a value list of (mask bit, value) pairs in bit order */
static inline uint16_t xc_create_window(xc *c, uint32_t wid, uint32_t parent, int x, int y, int w, int h, int bw, int cls,
                                 uint32_t mask, const uint32_t *values) {
  rq_begin(c, 1, 0);   /* depth CopyFromParent */
  rq32(c, wid);
  rq32(c, parent);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq16(c, (uint32_t)bw);
  rq16(c, (uint32_t)cls);
  rq32(c, 0);   /* visual CopyFromParent */
  rq32(c, mask);
  int n = 0;
  for (uint32_t m = mask; m; m &= m - 1)
    n++;
  for (int i = 0; i < n; i++)
    rq32(c, values[i]);
  return rq_send(c);
}

static inline uint16_t xc_simple(xc *c, uint8_t op, uint32_t id) {
  rq_begin(c, op, 0);
  rq32(c, id);
  return rq_send(c);
}

static inline uint16_t xc_change_property(xc *c, int mode, uint32_t w, uint32_t prop, uint32_t type, int format,
                                   const void *data, uint32_t nitems) {
  rq_begin(c, 18, (uint8_t)mode);
  rq32(c, w);
  rq32(c, prop);
  rq32(c, type);
  rq8(c, (uint32_t)format);
  rq8(c, 0);
  rq16(c, 0);
  rq32(c, nitems);
  const unsigned char *d = data;
  for (uint32_t i = 0; i < nitems; i++) {
    if (format == 8)
      rq8(c, d[i]);
    else if (format == 16)
      rq16(c, ((const uint16_t *)data)[i]);
    else
      rq32(c, ((const uint32_t *)data)[i]);
  }
  return rq_send(c);
}

static inline uint16_t xc_create_gc(xc *c, uint32_t gc, uint32_t d, uint32_t mask, const uint32_t *values) {
  rq_begin(c, 55, 0);
  rq32(c, gc);
  rq32(c, d);
  rq32(c, mask);
  int n = 0;
  for (uint32_t m = mask; m; m &= m - 1)
    n++;
  for (int i = 0; i < n; i++)
    rq32(c, values[i]);
  return rq_send(c);
}

/* GetImage ZPixmap of a 24/32-bit drawable: w*h pixels (malloc'd) */
static inline uint32_t *xc_get_image(xc *c, uint32_t d, int x, int y, int w, int h, uint16_t *seqout) {
  rq_begin(c, 73, 2);
  rq32(c, d);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq32(c, 0xffffffffu);
  uint16_t s = rq_send(c);
  if (seqout)
    *seqout = s;
  unsigned char *r = xc_reply(c, s);
  if (!r)
    return NULL;
  uint32_t *px = malloc((size_t)w * h * 4 + 4);
  if (!px) {
    free(r);
    return NULL;
  }
  /* 32 bpp, scanlines padded to 32 bits: no padding; pixels in the server's
   * image byte order */
  for (int i = 0; i < w * h; i++) {
    const unsigned char *p = r + 32 + (size_t)i * 4;
    uint32_t v = c->image_order ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]
                                : (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    px[i] = v & 0xffffff;
  }
  free(r);
  return px;
}

static inline uint32_t fnv32(const void *p, size_t n) {
  const unsigned char *b = p;
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++)
    h = (h ^ b[i]) * 16777619u;
  return h;
}

static inline double xc_now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

#endif
