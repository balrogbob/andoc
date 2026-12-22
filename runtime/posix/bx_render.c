/* bx_render.c - BX: the RENDER extension 0.11, protocol side: pictures,
 * picture formats, glyph sets, and the requests, which end in the
 * compositor of bx_pix.c. */
#include <stdlib.h>
#include <string.h>
#include "bx_render.h"

#define RENDER_ERROR 129
enum { BadPictFormat = RENDER_ERROR, BadPicture, BadPictOp, BadGlyphSet, BadGlyph };

const bx_format __bx_formats[BX_NFORMATS] = {
  [BX_ARGB32] = {32, 1, 1}, [BX_XRGB24] = {24, 0, 1}, [BX_XRGB32] = {32, 0, 1},
  [BX_A8] = {8, 1, 0}, [BX_A4] = {4, 1, 0}, [BX_A1] = {1, 1, 0},
};

static int fmt_get(uint32_t id) { return id >= BX_FMT_ID && id < BX_FMT_ID + BX_NFORMATS ? (int)(id - BX_FMT_ID) : -1; }

static int mask_bits(int fmt) { return fmt == BX_A1 ? 1 : fmt == BX_A4 ? 4 : 8; }

/* ---- pictures ---- */

static void pic_unref(bx_picture *p) {
  if (--p->refs > 0)
    return;
  if (p->d && !p->d->is_window)
    __bx_pixmap_unref((bx_pixmap *)p->d);
  if (p->clip.clip_mask)
    __bx_pixmap_unref(p->clip.clip_mask);
  free(p->clip.clip_rects);
  free(p->kernel);
  if (p->stops)
    free(p->stops - 1);
  free(p);
}

static void pic_destroy(bx_xres *x) { pic_unref((bx_picture *)x); }

static bx_picture *pic_new(int kind) {
  bx_picture *p = calloc(1, sizeof *p);
  if (p) {
    p->refs = 1;
    p->kind = kind;
    p->clip.nclip = -1;
  }
  return p;
}

bx_picture *__bx_picture_get(uint32_t id, uint32_t *bad, int *err) {
  bx_picture *p = __bx_lookup(id, BX_RES_PICTURE);
  if (!p) {
    *bad = id;
    *err = BadPicture;
  }
  return p;
}

/* the destination of a rendering request: a picture with a drawable */
static bx_picture *dst_get(uint32_t id, uint32_t *bad, int *err) {
  bx_picture *p = __bx_picture_get(id, bad, err);
  if (p && !p->d) {
    *bad = id;
    *err = BX_BadDrawable;
    return NULL;
  }
  return p;
}

/* all pictures, for the ones that go away with a window */
static void window_gone(bx_window *w) {
  while (w->pictures) {
    bx_picture *p = w->pictures;
    w->pictures = p->next_on_window;
    p->d = NULL;
    p->kind = BX_PIC_SOLID;   /* whatever still refers to it reads transparent */
    p->solid = 0;
    __bx_xres_free(&p->x);
  }
}

static void unlink_window(bx_picture *p) {
  if (p->d && p->d->is_window)
    for (bx_picture **pp = &((bx_window *)p->d)->pictures; *pp; pp = &(*pp)->next_on_window)
      if (*pp == p) {
        *pp = p->next_on_window;
        break;
      }
}

static void pic_free_id(bx_xres *x) {
  bx_picture *p = (bx_picture *)x;
  unlink_window(p);
  pic_destroy(x);
}

/* the stops beyond both ends, by repeat mode */
static void set_sentinels(bx_picture *p) {
  if (!p->stops)
    return;
  bx_stop *s = p->stops, *b = &s[-1], *e = &s[p->nstops];
  const bx_stop *first = &s[0], *last = &s[p->nstops - 1];
  switch (p->repeat) {
  case BX_REPEAT_NORMAL:
    *b = *last;
    b->x -= 1;
    *e = *first;
    e->x += 1;
    break;
  case BX_REPEAT_REFLECT:
    *b = *first;
    b->x = -b->x;
    *e = *last;
    e->x = 2 - e->x;
    break;
  default:
    *b = *first;
    b->x = -1e9;
    *e = *last;
    e->x = 1e9;
  }
}

static int popc(uint32_t m) {
  int n = 0;
  for (; m; m &= m - 1)
    n++;
  return n;
}

/* the value list of CreatePicture/ChangePicture at offset off */
static int pic_change(bx_req *r, bx_picture *p, uint32_t mask, size_t off, uint32_t *bad) {
  if (mask & ~0x1fffu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (r->len != off + 4 * (size_t)popc(mask))
    return BX_BadLength;
  for (int bit = 0; bit < 13; bit++) {
    if (!(mask & 1u << bit))
      continue;
    uint32_t v = R32(r, off);
    off += 4;
    static const uint8_t max[13] = {3, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 1};
    if (max[bit] && v > max[bit]) {
      *bad = v;
      return BX_BadValue;
    }
    switch (bit) {
    case 0:
      p->repeat = (uint8_t)v;
      set_sentinels(p);
      break;
    case 1: {   /* AlphaMap: checked, not applied */
      int err = 0;
      if (v) {
        bx_picture *a = __bx_picture_get(v, bad, &err);
        if (!a)
          return err;
        if (!a->d || a->d->is_window) {
          *bad = v;
          return BX_BadMatch;
        }
      }
      break;
    }
    case 2:
    case 3: break;
    case 4: p->clip.clip_x = (int16_t)v; break;
    case 5: p->clip.clip_y = (int16_t)v; break;
    case 6: {
      bx_pixmap *m = NULL;
      if (v) {
        m = __bx_lookup(v, BX_RES_PIXMAP);
        if (!m) {
          *bad = v;
          return BX_BadPixmap;
        }
        if (m->d.depth != 1)
          return BX_BadMatch;
        m->refs++;
      }
      if (p->clip.clip_mask)
        __bx_pixmap_unref(p->clip.clip_mask);
      p->clip.clip_mask = m;
      free(p->clip.clip_rects);
      p->clip.clip_rects = NULL;
      p->clip.nclip = -1;
      break;
    }
    case 7: p->graphics_exposures = (uint8_t)v; break;
    case 8: p->clip.subwindow_mode = (uint8_t)v; break;
    case 9: p->poly_edge = (uint8_t)v; break;
    case 10: p->poly_mode = (uint8_t)v; break;
    case 11: p->dither = v; break;
    case 12: p->component_alpha = (uint8_t)v; break;
    }
  }
  return 0;
}

static int create_picture(bx_req *r, uint32_t *bad) {
  if (r->len < 20)
    return BX_BadLength;
  uint32_t pid = R32(r, 4), did = R32(r, 8), fid = R32(r, 12), mask = R32(r, 16);
  if (!__bx_id_ok(r->c, pid)) {
    *bad = pid;
    return BX_BadIDChoice;
  }
  int err = 0;
  bx_drawable *d = __bx_drawable_get(r, did, &err);
  if (!d) {
    *bad = did;
    return err;
  }
  int f = fmt_get(fid);
  if (f < 0) {
    *bad = fid;
    return BadPictFormat;
  }
  if (__bx_formats[f].depth != d->depth || (d->is_window && ((bx_window *)d)->cls == 2))
    return BX_BadMatch;
  bx_picture *p = pic_new(BX_PIC_DRAWABLE);
  if (!p)
    return BX_BadAlloc;
  p->fmt = f;
  err = pic_change(r, p, mask, 20, bad);
  if (!err && __bx_xres_add(r->c, &p->x, pid, BX_RES_PICTURE, pic_free_id) < 0)
    err = BX_BadAlloc;
  if (err) {
    pic_unref(p);
    return err;
  }
  p->d = d;
  if (d->is_window) {
    p->next_on_window = ((bx_window *)d)->pictures;
    ((bx_window *)d)->pictures = p;
  } else {
    ((bx_pixmap *)d)->refs++;
  }
  return 0;
}

static int change_picture(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  int err = 0;
  bx_picture *p = __bx_picture_get(R32(r, 4), bad, &err);
  return p ? pic_change(r, p, R32(r, 8), 12, bad) : err;
}

static int set_clip_rectangles(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len - 12) % 8)
    return BX_BadLength;
  int err = 0;
  bx_picture *p = dst_get(R32(r, 4), bad, &err);
  if (!p)
    return err;
  int n = (int)((r->len - 12) / 8), k = 0;
  bx_rect *rs = malloc(sizeof *rs * (size_t)(n ? n : 1));
  if (!rs)
    return BX_BadAlloc;
  for (int i = 0; i < n; i++) {
    int x = (int16_t)R16(r, 12 + 8 * i), y = (int16_t)R16(r, 14 + 8 * i), w = R16(r, 16 + 8 * i), h = R16(r, 18 + 8 * i);
    if (w && h)
      rs[k++] = (bx_rect){x, y, x + w, y + h};
  }
  __bx_picture_clip(p, rs, k, (int16_t)R16(r, 8), (int16_t)R16(r, 10));
  return 0;
}

/* takes over rects (malloc'd; NULL with n < 0: no clip) */
void __bx_picture_clip(bx_picture *p, bx_rect *rects, int n, int x, int y) {
  if (p->clip.clip_mask)
    __bx_pixmap_unref(p->clip.clip_mask);
  p->clip.clip_mask = NULL;
  free(p->clip.clip_rects);
  p->clip.clip_rects = rects;
  p->clip.nclip = n;
  p->clip.clip_x = x;
  p->clip.clip_y = y;
}

static int set_transform(bx_req *r, uint32_t *bad) {
  if (r->len != 44)
    return BX_BadLength;
  int err = 0;
  bx_picture *p = __bx_picture_get(R32(r, 4), bad, &err);
  if (!p)
    return err;
  static const int32_t id[9] = {65536, 0, 0, 0, 65536, 0, 0, 0, 65536};
  for (int i = 0; i < 9; i++)
    p->t[i] = (int32_t)R32(r, 8 + 4 * i);
  p->has_transform = memcmp(p->t, id, sizeof id) != 0;
  return 0;
}

static const struct {
  const char *name;
  uint16_t alias;
  uint8_t filter;
} filters[] = {
  {"nearest", 0xffff, BX_FILTER_NEAREST}, {"bilinear", 0xffff, BX_FILTER_BILINEAR},
  {"fast", 0, BX_FILTER_NEAREST}, {"good", 1, BX_FILTER_BILINEAR}, {"best", 1, BX_FILTER_BILINEAR},
  {"convolution", 0xffff, BX_FILTER_CONVOLUTION},
};
#define NFILTERS (sizeof filters / sizeof filters[0])

static int query_filters(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  int err = 0;
  if (!__bx_drawable_get(r, R32(r, 4), &err)) {
    *bad = R32(r, 4);
    return err;
  }
  size_t bytes = 0;
  for (size_t i = 0; i < NFILTERS; i++)
    bytes += 1 + strlen(filters[i].name);
  size_t al = (NFILTERS * 2 + 3) & ~(size_t)3;
  unsigned char *p = __bx_reply(r->c, al + bytes);
  if (!p)
    return 0;
  bx_wr32(r->c, p + 8, NFILTERS);
  bx_wr32(r->c, p + 12, NFILTERS);
  unsigned char *q = p + 32 + al;
  for (size_t i = 0; i < NFILTERS; i++) {
    bx_wr16(r->c, p + 32 + 2 * i, filters[i].alias);
    size_t l = strlen(filters[i].name);
    *q++ = (unsigned char)l;
    memcpy(q, filters[i].name, l);
    q += l;
  }
  return 0;
}

static int set_filter(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  size_t n = R16(r, 8), off = 12 + ((n + 3) & ~(size_t)3);
  if (r->len < off)
    return BX_BadLength;
  int err = 0;
  bx_picture *p = __bx_picture_get(R32(r, 4), bad, &err);
  if (!p)
    return err;
  size_t np = (r->len - off) / 4, k = 0;
  while (k < NFILTERS && (strlen(filters[k].name) != n || memcmp(filters[k].name, r->p + 12, n)))
    k++;
  if (k == NFILTERS)
    return BX_BadName;
  int32_t *kernel = NULL;
  int cw = 0, ch = 0;
  if (filters[k].filter == BX_FILTER_CONVOLUTION) {
    if (np < 2)
      return BX_BadMatch;
    int32_t fw = (int32_t)R32(r, off), fh = (int32_t)R32(r, off + 4);
    cw = fw >> 16;
    ch = fh >> 16;
    if (fw <= 0 || fh <= 0 || (fw & 0xffff) || (fh & 0xffff) || (size_t)cw * (size_t)ch != np - 2)
      return BX_BadMatch;
    kernel = malloc(sizeof *kernel * (np - 2));
    if (!kernel)
      return BX_BadAlloc;
    for (size_t i = 0; i < np - 2; i++)
      kernel[i] = (int32_t)R32(r, off + 8 + 4 * i);
  } else if (np) {
    return BX_BadMatch;
  }
  free(p->kernel);
  p->kernel = kernel;
  p->cw = cw;
  p->ch = ch;
  p->filter = filters[k].filter;
  return 0;
}

/* ---- sources without a drawable ---- */

static uint32_t color_argb(bx_req *r, size_t off) {   /* xRenderColor: r g b a, 16 bits each */
  return (uint32_t)(R16(r, off + 6) >> 8) << 24 | (uint32_t)(R16(r, off) >> 8) << 16 |
         (uint32_t)(R16(r, off + 2) >> 8) << 8 | (uint32_t)(R16(r, off + 4) >> 8);
}

static double fixed(bx_req *r, size_t off) { return (int32_t)R32(r, off) / 65536.0; }

static int create_source(bx_req *r, uint32_t *bad, int kind) {
  static const uint8_t head[] = {[BX_PIC_SOLID] = 16, [BX_PIC_LINEAR] = 28, [BX_PIC_RADIAL] = 36, [BX_PIC_CONICAL] = 24};
  size_t h = head[kind];
  if (r->len < h || (kind == BX_PIC_SOLID && r->len != h))
    return BX_BadLength;
  uint32_t pid = R32(r, 4);
  if (!__bx_id_ok(r->c, pid)) {
    *bad = pid;
    return BX_BadIDChoice;
  }
  size_t n = 0;
  if (kind != BX_PIC_SOLID) {
    n = R32(r, h - 4);
    if (n > (r->len - h) / 12 || r->len != h + 12 * n)
      return BX_BadLength;
    if (n == 0) {
      *bad = 0;
      return BX_BadValue;
    }
    int32_t prev = 0;
    for (size_t i = 0; i < n; i++) {
      int32_t x = (int32_t)R32(r, h + 4 * i);
      if (x < prev || x > 65536) {
        *bad = (uint32_t)x;
        return BX_BadValue;
      }
      prev = x;
    }
  }
  bx_picture *p = pic_new(kind);
  if (!p)
    return BX_BadAlloc;
  p->fmt = BX_ARGB32;
  if (kind == BX_PIC_SOLID) {
    p->solid = color_argb(r, 8);
  } else {
    bx_stop *s = calloc(n + 2, sizeof *s);
    if (!s) {
      pic_unref(p);
      return BX_BadAlloc;
    }
    p->stops = s + 1;
    p->nstops = (int)n;
    for (size_t i = 0; i < n; i++) {
      bx_stop *t = &p->stops[i];
      size_t o = h + 4 * n + 8 * i;
      t->x = fixed(r, h + 4 * i);
      t->c[0] = (float)R16(r, o + 6) / 65535.0f;
      for (int k = 0; k < 3; k++)
        t->c[k + 1] = (float)R16(r, o + 2 * (size_t)k) / 65535.0f;
    }
    set_sentinels(p);
    if (kind == BX_PIC_LINEAR) {
      for (int i = 0; i < 4; i++)
        p->g[i] = fixed(r, 8 + 4 * (size_t)i);
    } else if (kind == BX_PIC_RADIAL) {
      p->g[0] = fixed(r, 8);
      p->g[1] = fixed(r, 12);
      p->g[2] = fixed(r, 24);
      p->g[3] = fixed(r, 16);
      p->g[4] = fixed(r, 20);
      p->g[5] = fixed(r, 28);
    } else {
      for (int i = 0; i < 3; i++)
        p->g[i] = fixed(r, 8 + 4 * (size_t)i);
    }
  }
  if (__bx_xres_add(r->c, &p->x, pid, BX_RES_PICTURE, pic_free_id) < 0) {
    pic_unref(p);
    return BX_BadAlloc;
  }
  return 0;
}

/* ---- compositing requests ---- */

/* The clip of a source or mask picture has no effect here, as in the X.Org
 * server: only the destination's does. */

static int composite(bx_req *r, uint32_t *bad) {
  if (r->len != 36)
    return BX_BadLength;
  int op = R8(r, 4), err = 0;
  uint32_t mid = R32(r, 12);
  int sx = (int16_t)R16(r, 20), sy = (int16_t)R16(r, 22), mx = (int16_t)R16(r, 24), my = (int16_t)R16(r, 26);
  int dx = (int16_t)R16(r, 28), dy = (int16_t)R16(r, 30), w = R16(r, 32), h = R16(r, 34);
  if (!__bx_op_ok(op)) {
    *bad = (uint32_t)op;
    return BadPictOp;
  }
  bx_picture *d = dst_get(R32(r, 16), bad, &err);
  bx_picture *s = d ? __bx_picture_get(R32(r, 8), bad, &err) : NULL;
  bx_picture *m = s && mid ? __bx_picture_get(mid, bad, &err) : NULL;
  if (err)
    return err;
  bx_target t;
  err = __bx_target_init(&t, d->d, &d->clip);
  if (err)
    return err;
  bx_rect rc = {dx, dy, dx + w, dy + h};
  __bx_composite(op, s, sx - dx, sy - dy, m, mx - dx, my - dy, NULL, &t, d->fmt, &rc);
  __bx_target_done(&t);
  return 0;
}

static int fill_rectangles(bx_req *r, uint32_t *bad) {
  if (r->len < 20 || (r->len - 20) % 8)
    return BX_BadLength;
  int op = R8(r, 4), err = 0;
  if (!__bx_op_ok(op)) {
    *bad = (uint32_t)op;
    return BadPictOp;
  }
  bx_picture *d = dst_get(R32(r, 8), bad, &err);
  if (!d)
    return err;
  bx_picture s = {.kind = BX_PIC_SOLID, .solid = color_argb(r, 12)};
  bx_target t;
  err = __bx_target_init(&t, d->d, &d->clip);
  if (err)
    return err;
  for (size_t o = 20; o + 8 <= r->len; o += 8) {
    int x = (int16_t)R16(r, o), y = (int16_t)R16(r, o + 2);
    bx_rect rc = {x, y, x + R16(r, o + 4), y + R16(r, o + 6)};
    __bx_composite(op, &s, 0, 0, NULL, 0, 0, NULL, &t, d->fmt, &rc);
  }
  __bx_target_done(&t);
  return 0;
}

/* ---- trapezoids and triangles ---- */

typedef struct trap {
  int32_t top, bottom;
  bx_line l, r;
} trap;

static int trap_valid(const trap *t) { return t->l.y1 != t->l.y2 && t->r.y1 != t->r.y2 && t->bottom > t->top; }

static int ifloor(int32_t v) { return v >> 16; }
static int iceil(int32_t v) { return (int)(((int64_t)v + 65535) >> 16); }

static bx_rect clip_bounds(const bx_target *t) {
  bx_rect b = {0, 0, 0, 0};
  for (int i = 0; i < t->clip.n; i++) {
    const bx_rect *r = &t->clip.r[i];
    if (!i)
      b = *r;
    if (r->x1 < b.x1)
      b.x1 = r->x1;
    if (r->y1 < b.y1)
      b.y1 = r->y1;
    if (r->x2 > b.x2)
      b.x2 = r->x2;
    if (r->y2 > b.y2)
      b.y2 = r->y2;
  }
  return b;
}

static int rect_and(bx_rect *a, const bx_rect *b) {
  if (a->x1 < b->x1)
    a->x1 = b->x1;
  if (a->y1 < b->y1)
    a->y1 = b->y1;
  if (a->x2 > b->x2)
    a->x2 = b->x2;
  if (a->y2 > b->y2)
    a->y2 = b->y2;
  return a->x1 < a->x2 && a->y1 < a->y2;
}

static int mask_new(bx_mask *m, const bx_rect *b, int ca) {
  memset(m, 0, sizeof *m);
  m->x = b->x1;
  m->y = b->y1;
  m->w = b->x2 - b->x1;
  m->h = b->y2 - b->y1;
  size_t n = (size_t)m->w * (size_t)m->h;
  if (ca)
    m->ca = calloc(n, 4);
  else
    m->a = calloc(n, 1);
  return m->a || m->ca;
}

static void traps_bounds(const trap *t, int n, bx_rect *b) {
  int first = 1;
  for (int i = 0; i < n; i++) {
    if (!trap_valid(&t[i]))
      continue;
    int32_t a = __bx_line_x(&t[i].l, t[i].top), c = __bx_line_x(&t[i].l, t[i].bottom);
    int32_t e = __bx_line_x(&t[i].r, t[i].top), f = __bx_line_x(&t[i].r, t[i].bottom);
    bx_rect q = {ifloor(a < c ? a : c), ifloor(t[i].top), iceil(e > f ? e : f) + 1, iceil(t[i].bottom)};
    if (first)
      *b = q;
    first = 0;
    if (q.x1 < b->x1)
      b->x1 = q.x1;
    if (q.y1 < b->y1)
      b->y1 = q.y1;
    if (q.x2 > b->x2)
      b->x2 = q.x2;
    if (q.y2 > b->y2)
      b->y2 = q.y2;
  }
  if (first)
    *b = (bx_rect){0, 0, 0, 0};
}

/* composites the union of n trapezoids as one mask */
static int composite_traps(int op, bx_picture *s, int sx, int sy, bx_target *t, bx_picture *d, int bits, const trap *tr,
                           int n) {
  bx_rect b, cb = clip_bounds(t);
  if (__bx_op_zero_src_noop(op)) {
    traps_bounds(tr, n, &b);
    if (!rect_and(&b, &cb))
      return 0;
  } else {
    b = cb;   /* the operator changes the pixels outside the shape too */
    if (b.x1 >= b.x2 || b.y1 >= b.y2)
      return 0;
  }
  bx_mask m;
  if (!mask_new(&m, &b, 0))
    return BX_BadAlloc;
  for (int i = 0; i < n; i++)
    if (trap_valid(&tr[i]))
      __bx_mask_trap(&m, bits, tr[i].top, tr[i].bottom, &tr[i].l, &tr[i].r);
  __bx_composite(op, s, sx, sy, NULL, 0, 0, &m, t, d->fmt, &b);
  free(m.a);
  return 0;
}

/* splits triangle abc at its middle vertex into two trapezoids */
static int triangle_traps(const int32_t p[6], trap *out) {
  const int32_t *a = p, *b = p + 2, *c = p + 4, *x;
  if (a[1] > b[1] || (a[1] == b[1] && a[0] > b[0])) {
    x = a;
    a = b;
    b = x;
  }
  if (b[1] > c[1] || (b[1] == c[1] && b[0] > c[0])) {
    x = b;
    b = c;
    c = x;
  }
  if (a[1] > b[1] || (a[1] == b[1] && a[0] > b[0])) {
    x = a;
    a = b;
    b = x;
  }
  /* a is the top vertex, c the bottom one; is b left or right of ac? */
  int64_t ux = (int64_t)c[0] - a[0], uy = (int64_t)c[1] - a[1], vx = (int64_t)b[0] - a[0], vy = (int64_t)b[1] - a[1];
  double cross = (double)ux * (double)vy - (double)uy * (double)vx;
  if (cross == 0)
    return 0;
  bx_line ac = {a[0], a[1], c[0], c[1]}, ab = {a[0], a[1], b[0], b[1]}, bc = {b[0], b[1], c[0], c[1]};
  int left = cross > 0;   /* b is on the left */
  int n = 0;
  if (b[1] > a[1])
    out[n++] = (trap){a[1], b[1], left ? ab : ac, left ? ac : ab};
  if (c[1] > b[1])
    out[n++] = (trap){b[1], c[1], left ? bc : ac, left ? ac : bc};
  return n;
}

/* Trapezoids, Triangles, TriStrip, TriFan */
static int polys(bx_req *r, uint32_t *bad) {
  size_t unit = r->data == 10 ? 40 : r->data == 11 ? 24 : 8;
  if (r->len < 24 || (r->len - 24) % unit)
    return BX_BadLength;
  int op = R8(r, 4), err = 0;
  uint32_t mf = R32(r, 16);
  if (!__bx_op_ok(op)) {
    *bad = (uint32_t)op;
    return BadPictOp;
  }
  bx_picture *s = __bx_picture_get(R32(r, 8), bad, &err);
  bx_picture *d = s ? dst_get(R32(r, 12), bad, &err) : NULL;
  if (err)
    return err;
  int mfmt = -1;
  if (mf) {
    mfmt = fmt_get(mf);
    if (mfmt < 0) {
      *bad = mf;
      return BadPictFormat;
    }
  }
  size_t cnt = (r->len - 24) / unit;
  if (r->data >= 12)
    cnt = cnt < 3 ? 0 : cnt - 2;
  if (!cnt)
    return 0;
  trap *tr = malloc(sizeof *tr * cnt * (r->data == 10 ? 1 : 2));
  int *shape = r->data == 10 || mf ? NULL : malloc(sizeof *shape * (cnt + 1));
  if (!tr || (r->data != 10 && !mf && !shape)) {
    free(tr);
    free(shape);
    return BX_BadAlloc;
  }
  int n = 0;
  int32_t ox = 0, oy = 0;   /* the first vertex: the source is aligned to it */
  if (r->data == 10) {
    for (size_t i = 0; i < cnt; i++) {
      size_t o = 24 + 40 * i;
      int32_t v[10];
      for (int k = 0; k < 10; k++)
        v[k] = (int32_t)R32(r, o + 4 * (size_t)k);
      tr[n++] = (trap){v[0], v[1], {v[2], v[3], v[4], v[5]}, {v[6], v[7], v[8], v[9]}};
    }
    ox = tr[0].l.x1;
    oy = tr[0].l.y1;
  } else {
    for (size_t i = 0; i < cnt; i++) {
      size_t at[3];
      if (r->data == 11)
        at[0] = 3 * i, at[1] = 3 * i + 1, at[2] = 3 * i + 2;
      else
        at[0] = r->data == 12 ? i : 0, at[1] = i + 1, at[2] = i + 2;
      int32_t p[6];
      for (int k = 0; k < 3; k++) {
        p[2 * k] = (int32_t)R32(r, 24 + 8 * at[k]);
        p[2 * k + 1] = (int32_t)R32(r, 28 + 8 * at[k]);
      }
      if (i == 0) {
        ox = p[0];
        oy = p[1];
      }
      if (shape)
        shape[i] = n;
      n += triangle_traps(p, tr + n);
    }
    if (shape)
      shape[cnt] = n;
  }
  bx_target t;
  err = __bx_target_init(&t, d->d, &d->clip);
  if (!err) {
    int sx = (int16_t)R16(r, 20) - ifloor(ox), sy = (int16_t)R16(r, 22) - ifloor(oy);
    if (mf) {
      err = composite_traps(op, s, sx, sy, &t, d, mask_bits(mfmt), tr, n);
    } else {
      int bits = d->poly_edge == 0 ? 1 : 8;   /* Sharp, Smooth */
      for (size_t i = 0; i < cnt && !err; i++) {
        int a = shape ? shape[i] : (int)i, b = shape ? shape[i + 1] : (int)i + 1;
        if (a < b)
          err = composite_traps(op, s, sx, sy, &t, d, bits, tr + a, b - a);
      }
    }
    __bx_target_done(&t);
  }
  free(tr);
  free(shape);
  return err;
}

static int add_traps(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len - 12) % 24)
    return BX_BadLength;
  int err = 0;
  bx_picture *d = dst_get(R32(r, 4), bad, &err);
  if (!d)
    return err;
  if (__bx_formats[d->fmt].rgb)
    return BX_BadMatch;
  int n = (int)((r->len - 12) / 24);
  int32_t dx = (int16_t)R16(r, 8) * 65536, dy = (int16_t)R16(r, 10) * 65536;
  trap *tr = malloc(sizeof *tr * (size_t)(n ? n : 1));
  if (!tr)
    return BX_BadAlloc;
  for (int i = 0; i < n; i++) {
    int32_t v[6];   /* top: l r y, bottom: l r y */
    for (int k = 0; k < 6; k++)
      v[k] = (int32_t)(R32(r, 12 + 24 * (size_t)i + 4 * (size_t)k) + (uint32_t)(k % 3 == 2 ? dy : dx));
    tr[i] = (trap){v[2], v[5], {v[0], v[2], v[3], v[5]}, {v[1], v[2], v[4], v[5]}};
  }
  bx_picture white = {.kind = BX_PIC_SOLID, .solid = 0xffffffffu};
  bx_target t;
  err = __bx_target_init(&t, d->d, &d->clip);
  if (!err) {
    err = composite_traps(12, &white, 0, 0, &t, d, mask_bits(d->fmt), tr, n);
    __bx_target_done(&t);
  }
  free(tr);
  return err;
}

/* ---- glyphs ---- */

typedef struct glyph {
  uint32_t id;
  int w, h, x, y, xoff, yoff;
  uint8_t *a;          /* 0..255 coverage, for the alpha-only formats */
  uint32_t *ca;        /* ARGB32 (and XRGB) glyph sets */
} glyph;

typedef struct glyphs {
  int refs, fmt;
  glyph **tab;         /* open addressing by id */
  size_t cap, n;
} glyphs;

typedef struct glyphset {
  bx_xres x;
  glyphs *g;
} glyphset;

static size_t gslot(const glyphs *g, uint32_t id) {
  size_t i = (id * 2654435761u >> 7) & (g->cap - 1);
  while (g->tab[i] && g->tab[i]->id != id)
    i = (i + 1) & (g->cap - 1);
  return i;
}

static glyph *gfind(const glyphs *g, uint32_t id) { return g->cap ? g->tab[gslot(g, id)] : NULL; }

static void glyph_free(glyph *y) {
  free(y->a);
  free(y->ca);
  free(y);
}

static int gput(glyphs *g, glyph *y) {
  if ((g->n + 1) * 2 > g->cap) {
    size_t oc = g->cap, nc = oc ? oc * 2 : 64;
    glyph **old = g->tab, **nt = calloc(nc, sizeof *nt);
    if (!nt)
      return -1;
    g->tab = nt;
    g->cap = nc;
    for (size_t i = 0; i < oc; i++)
      if (old[i])
        nt[gslot(g, old[i]->id)] = old[i];
    free(old);
  }
  size_t i = gslot(g, y->id);
  if (g->tab[i])
    glyph_free(g->tab[i]);
  else
    g->n++;
  g->tab[i] = y;
  return 0;
}

static void gdel(glyphs *g, uint32_t id) {
  size_t i = gslot(g, id), m = g->cap - 1;
  glyph_free(g->tab[i]);
  g->tab[i] = NULL;
  g->n--;
  for (size_t j = (i + 1) & m; g->tab[j]; j = (j + 1) & m) {   /* close the gap */
    glyph *y = g->tab[j];
    g->tab[j] = NULL;
    g->tab[gslot(g, y->id)] = y;
  }
}

static void set_destroy(bx_xres *x) {
  glyphs *g = ((glyphset *)x)->g;
  if (--g->refs == 0) {
    for (size_t i = 0; i < g->cap; i++)
      if (g->tab[i])
        glyph_free(g->tab[i]);
    free(g->tab);
    free(g);
  }
  free(x);
}

static glyphs *set_get(uint32_t id, uint32_t *bad, int *err) {
  glyphset *s = __bx_lookup(id, BX_RES_GLYPHSET);
  if (!s) {
    *bad = id;
    *err = BadGlyphSet;
    return NULL;
  }
  return s->g;
}

static int new_glyphset(bx_req *r, uint32_t *bad) {   /* CreateGlyphSet, ReferenceGlyphSet */
  if (r->len != 12)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (!__bx_id_ok(r->c, id)) {
    *bad = id;
    return BX_BadIDChoice;
  }
  int err = 0;
  glyphs *g = NULL;
  if (r->data == 17) {
    int f = fmt_get(R32(r, 8));
    if (f < 0) {
      *bad = R32(r, 8);
      return BadPictFormat;
    }
    g = calloc(1, sizeof *g);
    if (!g)
      return BX_BadAlloc;
    g->fmt = f;
  } else {
    g = set_get(R32(r, 8), bad, &err);
    if (!g)
      return err;
  }
  glyphset *s = calloc(1, sizeof *s);
  if (!s) {
    if (!g->refs)
      free(g);
    return BX_BadAlloc;
  }
  g->refs++;
  s->g = g;
  if (__bx_xres_add(r->c, &s->x, id, BX_RES_GLYPHSET, set_destroy) < 0) {
    set_destroy(&s->x);
    return BX_BadAlloc;
  }
  return 0;
}

static int add_glyphs(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  int err = 0;
  glyphs *g = set_get(R32(r, 4), bad, &err);
  if (!g)
    return err;
  size_t n = R32(r, 8);
  if (n > (r->len - 12) / 16)
    return BX_BadLength;
  size_t info = 12 + 4 * n, img = info + 12 * n;
  int depth = __bx_formats[g->fmt].depth, bpp = __bx_image_bpp(depth);
  for (size_t i = 0; i < n; i++) {
    size_t o = info + 12 * i;
    int w = R16(r, o), h = R16(r, o + 2);
    size_t stride = __bx_image_stride(2, depth, w), size = stride * (size_t)h;
    if (size > r->len - img)
      return BX_BadLength;
    glyph *y = calloc(1, sizeof *y);
    if (!y)
      return BX_BadAlloc;
    y->id = R32(r, 12 + 4 * i);
    y->w = w;
    y->h = h;
    y->x = (int16_t)R16(r, o + 4);
    y->y = (int16_t)R16(r, o + 6);
    y->xoff = (int16_t)R16(r, o + 8);
    y->yoff = (int16_t)R16(r, o + 10);
    size_t px = (size_t)w * (size_t)h;
    if (px) {
      if (bpp == 32)
        y->ca = malloc(px * 4);
      else
        y->a = malloc(px);
      if (!y->a && !y->ca) {
        glyph_free(y);
        return BX_BadAlloc;
      }
      for (int j = 0; j < h; j++) {
        const unsigned char *s = r->p + img + stride * (size_t)j;
        size_t k = (size_t)j * (size_t)w;
        for (int x = 0; x < w; x++)
          if (bpp == 32)
            y->ca[k + (size_t)x] = bx_le32(s + 4 * (size_t)x) | (__bx_formats[g->fmt].alpha ? 0 : 0xff000000u);
          else if (depth == 8)
            y->a[k + (size_t)x] = s[x];
          else if (depth == 4)
            y->a[k + (size_t)x] = (uint8_t)((s[x] & 15) * 17);
          else
            y->a[k + (size_t)x] = s[x >> 3] >> (x & 7) & 1 ? 255 : 0;
      }
    }
    img += size;
    if (gput(g, y) < 0) {
      glyph_free(y);
      return BX_BadAlloc;
    }
  }
  return 0;
}

static int free_glyphs(bx_req *r, uint32_t *bad) {
  if (r->len < 8)
    return BX_BadLength;
  int err = 0;
  glyphs *g = set_get(R32(r, 4), bad, &err);
  if (!g)
    return err;
  for (size_t o = 8; o + 4 <= r->len; o += 4) {
    uint32_t id = R32(r, o);
    if (!gfind(g, id)) {
      *bad = id;
      return BadGlyph;
    }
    gdel(g, id);
  }
  return 0;
}

typedef struct placed {
  const glyph *g;
  int x, y;            /* its top left pixel */
} placed;

static uint8_t sat8(uint32_t v) { return (uint8_t)(v > 255 ? 255 : v); }

/* adds glyph p to mask m (its part inside m); bits is 1 for an a1 mask */
static void mask_glyph(bx_mask *m, const placed *p, int bits) {
  const glyph *g = p->g;
  int x1 = p->x > m->x ? p->x : m->x, x2 = p->x + g->w < m->x + m->w ? p->x + g->w : m->x + m->w;
  int y1 = p->y > m->y ? p->y : m->y, y2 = p->y + g->h < m->y + m->h ? p->y + g->h : m->y + m->h;
  for (int y = y1; y < y2 && x1 < x2; y++) {
    size_t s = (size_t)(y - p->y) * (size_t)g->w + (size_t)(x1 - p->x);
    size_t d = (size_t)(y - m->y) * (size_t)m->w + (size_t)(x1 - m->x);
    int n = x2 - x1;
    if (bits == 1) {
      for (int i = 0; i < n; i++)
        if ((g->a ? g->a[s + (size_t)i] : g->ca[s + (size_t)i] >> 24) >= 128)
          m->a[d + (size_t)i] = 255;
    } else if (m->a && g->a) {
      for (int i = 0; i < n; i++)
        m->a[d + (size_t)i] = sat8((uint32_t)m->a[d + (size_t)i] + g->a[s + (size_t)i]);
    } else if (m->a) {
      for (int i = 0; i < n; i++)
        m->a[d + (size_t)i] = sat8((uint32_t)m->a[d + (size_t)i] + (g->ca[s + (size_t)i] >> 24));
    } else {
      for (int i = 0; i < n; i++) {
        uint32_t v = g->ca ? g->ca[s + (size_t)i] : g->a[s + (size_t)i] * 0x01010101u, o = m->ca[d + (size_t)i], q = 0;
        for (int k = 0; k < 32; k += 8)
          q |= (uint32_t)sat8((v >> k & 255) + (o >> k & 255)) << k;
        m->ca[d + (size_t)i] = q;
      }
    }
  }
}

static int composite_glyphs(bx_req *r, uint32_t *bad) {
  size_t unit = r->data == 23 ? 1 : r->data == 24 ? 2 : 4;
  if (r->len < 28)
    return BX_BadLength;
  int op = R8(r, 4), err = 0;
  uint32_t mf = R32(r, 16);
  if (!__bx_op_ok(op)) {
    *bad = (uint32_t)op;
    return BadPictOp;
  }
  bx_picture *s = __bx_picture_get(R32(r, 8), bad, &err);
  bx_picture *d = s ? dst_get(R32(r, 12), bad, &err) : NULL;
  if (err)
    return err;
  int mfmt = -1;
  if (mf) {
    mfmt = fmt_get(mf);
    if (mfmt < 0) {
      *bad = mf;
      return BadPictFormat;
    }
  }
  glyphs *g = set_get(R32(r, 20), bad, &err);
  if (!g)
    return err;
  /* the glyphs and their places */
  placed small[256], *pl = small;
  size_t n = 0, cap = 256;
  int x = 0, y = 0, first = 1, fx = 0, fy = 0;
  bx_rect b = {0, 0, 0, 0};
  size_t o = 28;
  while (r->len - o >= 8) {
    size_t len = R8(r, o);
    if (len == 255) {
      if (r->len - o < 12) {   /* a whole item head, then the glyph set */
        err = BX_BadLength;
        break;
      }
      g = set_get(R32(r, o + 8), bad, &err);
      if (!g)
        break;
      o += 12;
      continue;
    }
    x += (int16_t)R16(r, o + 4);
    y += (int16_t)R16(r, o + 6);
    if (first) {
      fx = x;
      fy = y;
      first = 0;
    }
    o += 8;
    size_t bytes = (len * unit + 3) & ~(size_t)3;
    if (r->len - o < len * unit) {
      err = BX_BadLength;
      break;
    }
    for (size_t i = 0; i < len; i++) {
      uint32_t id = unit == 1 ? R8(r, o + i) : unit == 2 ? R16(r, o + 2 * i) : R32(r, o + 4 * i);
      const glyph *gl = gfind(g, id);
      if (!gl) {
        *bad = id;
        err = BadGlyph;
        break;
      }
      if (gl->w && gl->h) {
        if (n == cap) {
          placed *np = malloc(sizeof *np * cap * 2);
          if (!np) {
            err = BX_BadAlloc;
            break;
          }
          memcpy(np, pl, sizeof *np * n);
          if (pl != small)
            free(pl);
          pl = np;
          cap *= 2;
        }
        placed p = {gl, x - gl->x, y - gl->y};
        bx_rect q = {p.x, p.y, p.x + gl->w, p.y + gl->h};
        if (!n)
          b = q;
        if (q.x1 < b.x1)
          b.x1 = q.x1;
        if (q.y1 < b.y1)
          b.y1 = q.y1;
        if (q.x2 > b.x2)
          b.x2 = q.x2;
        if (q.y2 > b.y2)
          b.y2 = q.y2;
        pl[n++] = p;
      }
      x += gl->xoff;
      y += gl->yoff;
    }
    if (err)
      break;
    o += bytes < r->len - o ? bytes : r->len - o;
  }
  bx_target t;
  if (!err && n && !(err = __bx_target_init(&t, d->d, &d->clip))) {
    int sx = (int16_t)R16(r, 24) - fx, sy = (int16_t)R16(r, 26) - fy;
    bx_rect cb = clip_bounds(&t);
    if (mf) {
      bx_mask m;
      if (rect_and(&b, &cb)) {
        if (mask_new(&m, &b, __bx_formats[mfmt].rgb)) {
          for (size_t i = 0; i < n; i++)
            mask_glyph(&m, &pl[i], mask_bits(mfmt));
          __bx_composite(op, s, sx, sy, NULL, 0, 0, &m, &t, d->fmt, &b);
          free(m.a);
          free(m.ca);
        } else {
          err = BX_BadAlloc;
        }
      }
    } else {
      for (size_t i = 0; i < n; i++) {
        const glyph *gl = pl[i].g;
        bx_mask m = {pl[i].x, pl[i].y, gl->w, gl->h, gl->a, gl->ca};
        bx_rect q = {m.x, m.y, m.x + m.w, m.y + m.h};
        if (rect_and(&q, &cb))
          __bx_composite(op, s, sx, sy, NULL, 0, 0, &m, &t, d->fmt, &q);
      }
    }
    __bx_target_done(&t);
  }
  if (pl != small)
    free(pl);
  return err;
}

/* ---- cursors ---- */

static int create_cursor(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t cid = R32(r, 4);
  int hx = R16(r, 12), hy = R16(r, 14), err = 0;
  if (!__bx_id_ok(r->c, cid)) {
    *bad = cid;
    return BX_BadIDChoice;
  }
  bx_picture *s = dst_get(R32(r, 8), bad, &err);
  if (!s)
    return err;
  int w = s->d->width, h = s->d->height;
  if (hx >= w || hy >= h)
    return BX_BadMatch;
  if (w > 1024 || h > 1024)
    return BX_BadAlloc;
  uint32_t *px = malloc((size_t)w * (size_t)h * 4);
  if (!px)
    return BX_BadAlloc;
  for (int y = 0; y < h; y++)
    __bx_picture_read(s, 0, y, w, px + (size_t)y * (size_t)w);
  return __bx_cursor_new_argb(r->c, cid, px, w, h, hx, hy);
}

static int create_anim_cursor(bx_req *r, uint32_t *bad) {
  if (r->len < 8 || (r->len - 8) % 8)
    return BX_BadLength;
  uint32_t cid = R32(r, 4);
  size_t n = (r->len - 8) / 8;
  if (!__bx_id_ok(r->c, cid)) {
    *bad = cid;
    return BX_BadIDChoice;
  }
  if (!n)
    return BX_BadValue;
  bx_cursor **f = malloc(sizeof *f * n);
  uint32_t *ms = malloc(sizeof *ms * n);
  int err = f && ms ? 0 : BX_BadAlloc;
  for (size_t i = 0; i < n && !err; i++) {
    f[i] = __bx_lookup(R32(r, 8 + 8 * i), BX_RES_CURSOR);
    ms[i] = R32(r, 12 + 8 * i);
    if (!f[i]) {
      *bad = R32(r, 8 + 8 * i);
      err = BX_BadCursor;
    } else if (f[i]->nframes) {
      err = BX_BadMatch;   /* animations do not nest */
    }
  }
  if (!err)
    err = __bx_cursor_new_anim(r->c, cid, f, ms, (int)n);
  free(f);
  free(ms);
  return err;
}

/* ---- queries ---- */

static int query_formats(bx_req *r) {
  if (r->len != 4)
    return BX_BadLength;
  bx_client *c = r->c;
  /* 28 bytes a format; one screen (8) with 5 depths (8 each) and 2 visuals
   * (8 each); one subpixel order (4) */
  static const uint8_t depths[5] = {24, 1, 4, 8, 32};
  size_t size = 28 * BX_NFORMATS + 8 + 5 * 8 + 2 * 8 + 4;
  unsigned char *p = __bx_reply(c, size);
  if (!p)
    return 0;
  bx_wr32(c, p + 8, BX_NFORMATS);
  bx_wr32(c, p + 12, 1);
  bx_wr32(c, p + 16, 5);
  bx_wr32(c, p + 20, 2);
  bx_wr32(c, p + 24, 1);
  unsigned char *q = p + 32;
  for (int i = 0; i < BX_NFORMATS; i++, q += 28) {
    const bx_format *f = &__bx_formats[i];
    bx_wr32(c, q, BX_FMT_ID + (uint32_t)i);
    q[4] = 1;   /* Direct */
    q[5] = f->depth;
    if (f->rgb) {
      bx_wr16(c, q + 8, 16);
      bx_wr16(c, q + 10, 255);
      bx_wr16(c, q + 12, 8);
      bx_wr16(c, q + 14, 255);
      bx_wr16(c, q + 16, 0);
      bx_wr16(c, q + 18, 255);
    }
    if (f->alpha) {
      bx_wr16(c, q + 20, f->rgb ? 24 : 0);
      bx_wr16(c, q + 22, f->depth >= 8 ? 255 : (1u << f->depth) - 1);
    }
  }
  bx_wr32(c, q, 5);
  bx_wr32(c, q + 4, BX_FMT_ID + BX_XRGB24);   /* fallback */
  q += 8;
  for (int i = 0; i < 5; i++) {
    int v = depths[i] >= 24;
    q[0] = depths[i];
    bx_wr16(c, q + 2, (uint32_t)v);
    q += 8;
    if (v) {
      bx_wr32(c, q, depths[i] == 24 ? __bx.root_visual : __bx.argb_visual);
      bx_wr32(c, q + 4, BX_FMT_ID + (depths[i] == 24 ? BX_XRGB24 : BX_ARGB32));
      q += 8;
    }
  }
  bx_wr32(c, q, __bx_host_subpixel());
  return 0;
}

static int dispatch(bx_req *r, uint32_t *bad) {
  int err = 0;
  switch (r->data) {
  case 0: {
    if (r->len != 12)
      return BX_BadLength;
    unsigned char *p = __bx_reply(r->c, 0);
    if (p) {
      bx_wr32(r->c, p + 8, 0);
      bx_wr32(r->c, p + 12, 11);
    }
    return 0;
  }
  case 1: return query_formats(r);
  case 2:   /* QueryPictIndexValues: there are no indexed formats */
    if (r->len != 8)
      return BX_BadLength;
    if (fmt_get(R32(r, 4)) < 0) {
      *bad = R32(r, 4);
      return BadPictFormat;
    }
    return BX_BadMatch;
  case 4: return create_picture(r, bad);
  case 5: return change_picture(r, bad);
  case 6: return set_clip_rectangles(r, bad);
  case 7: {
    if (r->len != 8)
      return BX_BadLength;
    bx_picture *p = __bx_picture_get(R32(r, 4), bad, &err);
    if (p)
      __bx_xres_free(&p->x);
    return err;
  }
  case 8: return composite(r, bad);
  case 10:
  case 11:
  case 12:
  case 13: return polys(r, bad);
  case 17:
  case 18: return new_glyphset(r, bad);
  case 19: {
    if (r->len != 8)
      return BX_BadLength;
    glyphset *s = __bx_lookup(R32(r, 4), BX_RES_GLYPHSET);
    if (!s) {
      *bad = R32(r, 4);
      return BadGlyphSet;
    }
    __bx_xres_free(&s->x);
    return 0;
  }
  case 20: return add_glyphs(r, bad);
  case 22: return free_glyphs(r, bad);
  case 23:
  case 24:
  case 25: return composite_glyphs(r, bad);
  case 26: return fill_rectangles(r, bad);
  case 27: return create_cursor(r, bad);
  case 28: return set_transform(r, bad);
  case 29: return query_filters(r, bad);
  case 30: return set_filter(r, bad);
  case 31: return create_anim_cursor(r, bad);
  case 32: return add_traps(r, bad);
  case 33: return create_source(r, bad, BX_PIC_SOLID);
  case 34: return create_source(r, bad, BX_PIC_LINEAR);
  case 35: return create_source(r, bad, BX_PIC_RADIAL);
  case 36: return create_source(r, bad, BX_PIC_CONICAL);
  }
  return BX_BadRequest;
}

const bx_ext __bx_ext_render = {.name = "RENDER", .major = 132, .first_error = RENDER_ERROR, .dispatch = dispatch,
                                .window_gone = window_gone};
