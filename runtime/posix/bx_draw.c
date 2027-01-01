/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_draw.c - BX: pixmaps, GCs, clipping and drawing: points, lines (thin,
 * wide, dashed), rectangles, polygons, arcs, area copies and images.
 *
 * Every drawable keeps one uint32_t per pixel: windows draw into their
 * top-level's backing store (top-down 32 bpp, the TrueColor layout
 * 0x00RRGGBB, which is also what the Win32 DIB wants), pixmaps into their
 * own buffer. Rasterizers produce horizontal spans; spans are clipped by
 * the target's region (window visibility, GC clip) and written with the
 * GC's function, plane mask and fill style. Filled shapes sample pixel
 * centres, which are at integer coordinates, with the protocol's rules for
 * centres on an edge. */
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "bx_internal.h"

/* ---- pixmaps ---- */

void __bx_pixmap_unref(bx_pixmap *p) {
  if (!p || --p->refs > 0)
    return;
  if (__bx_ndamage)
    __bx_damage_drawable_gone(&p->d);
  if (p->shared)
    p->release(p);
  else
    free(p->px);
  free(p);
}

bx_drawable *__bx_drawable_get(bx_req *r, uint32_t id, int *err) {
  (void)r;
  bx_res *res = __bx_lookup_any(id);
  if (res && res->type == BX_RES_WINDOW && !((bx_window *)res)->destroyed)
    return (bx_drawable *)res;
  if (res && res->type == BX_RES_PIXMAP)
    return (bx_drawable *)res;
  *err = BX_BadDrawable;
  return NULL;
}

int __bx_CreatePixmap(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  int depth = R8(r, 1);
  uint32_t pid = R32(r, 4), did = R32(r, 8);
  int w = R16(r, 12), h = R16(r, 14);
  if (!__bx_id_ok(r->c, pid)) {
    *bad = pid;
    return BX_BadIDChoice;
  }
  int err = 0;
  if (!__bx_drawable_get(r, did, &err)) {
    *bad = did;
    return err;
  }
  if (w == 0 || h == 0) {
    *bad = 0;
    return BX_BadValue;
  }
  if (depth != 1 && depth != 4 && depth != 8 && depth != 24 && depth != 32) {
    *bad = (uint32_t)depth;
    return BX_BadValue;
  }
  bx_pixmap *p = calloc(1, sizeof *p);
  if (!p)
    return BX_BadAlloc;
  p->px = calloc((size_t)w * (size_t)h, sizeof(uint32_t));
  if (!p->px) {
    free(p);
    return BX_BadAlloc;
  }
  p->d.r.id = pid;
  p->d.r.type = BX_RES_PIXMAP;
  p->d.r.owner = r->c;
  p->d.depth = (uint8_t)depth;
  p->d.width = w;
  p->d.height = h;
  p->refs = 1;
  if (__bx_add(&p->d.r) < 0) {
    __bx_pixmap_unref(p);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_FreePixmap(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t pid = R32(r, 4);
  bx_pixmap *p = __bx_lookup(pid, BX_RES_PIXMAP);
  if (!p) {
    *bad = pid;
    return BX_BadPixmap;
  }
  __bx_remove(pid);
  p->d.r.owner = NULL;
  __bx_pixmap_unref(p);
  return 0;
}

/* ---- GCs ---- */

void __bx_gc_free(bx_gc *g) {
  if (g->tile)
    __bx_pixmap_unref(g->tile);
  if (g->stipple)
    __bx_pixmap_unref(g->stipple);
  if (g->clip_mask)
    __bx_pixmap_unref(g->clip_mask);
  __bx_font_unref(g->font);
  free(g->clip_rects);
  free(g->dashes);
  free(g);
}

static void gc_defaults(bx_gc *g) {
  g->function = 3;
  g->plane_mask = 0xffffffffu;
  g->fg = 0;
  g->bg = 1;
  g->cap_style = 1;
  g->fill_rule = 0;
  g->arc_mode = 1;
  g->graphics_exposures = 1;
  g->nclip = -1;
  g->dashes = malloc(1);
  if (g->dashes) {
    g->dashes[0] = 4;
    g->ndashes = 1;
  }
}

/* parses a GC value list into g (validating first, applying after) */
static int gc_change(bx_req *r, bx_gc *g, uint32_t mask, const unsigned char *v, size_t vlen, uint32_t *bad) {
  if (mask & ~0x7fffffu) {
    *bad = mask;
    return BX_BadValue;
  }
  uint32_t vals[23];
  int k = 0;
  for (int bit = 0; bit < 23; bit++) {
    if (!(mask & (1u << bit)))
      continue;
    if ((size_t)(k + 1) * 4 > vlen)
      return BX_BadLength;
    vals[bit] = bx_rd32(r->c, v + 4 * k);
    k++;
  }
  bx_pixmap *tile = NULL, *stip = NULL, *clip = NULL;
  /* validate */
  for (int bit = 0; bit < 23; bit++) {
    if (!(mask & (1u << bit)))
      continue;
    uint32_t val = vals[bit];
    static const uint32_t maxv[23] = {15, 0, 0, 0, 0xffff, 2, 3, 2, 3, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0xffff, 255, 1};
    if (maxv[bit] && val > maxv[bit]) {
      *bad = val;
      return BX_BadValue;
    }
    switch (bit) {
    case 10:
      tile = __bx_lookup(val, BX_RES_PIXMAP);
      if (!tile) {
        *bad = val;
        return BX_BadPixmap;
      }
      if (tile->d.depth != g->depth)
        return BX_BadMatch;
      break;
    case 11:
      stip = __bx_lookup(val, BX_RES_PIXMAP);
      if (!stip) {
        *bad = val;
        return BX_BadPixmap;
      }
      if (stip->d.depth != 1)
        return BX_BadMatch;
      break;
    case 14:
      if (!__bx_lookup(val, BX_RES_FONT)) {
        *bad = val;
        return BX_BadFont;
      }
      break;
    case 19:
      if (val) {
        clip = __bx_lookup(val, BX_RES_PIXMAP);
        if (!clip) {
          *bad = val;
          return BX_BadPixmap;
        }
        if (clip->d.depth != 1)
          return BX_BadMatch;
      }
      break;
    case 21:
      if (val == 0) {
        *bad = 0;
        return BX_BadValue;
      }
      break;
    }
  }
  /* apply */
  for (int bit = 0; bit < 23; bit++) {
    if (!(mask & (1u << bit)))
      continue;
    uint32_t val = vals[bit];
    switch (bit) {
    case 0: g->function = (uint8_t)val; break;
    case 1: g->plane_mask = val; break;
    case 2: g->fg = val; break;
    case 3: g->bg = val; break;
    case 4: g->line_width = (uint16_t)val; break;
    case 5: g->line_style = (uint8_t)val; break;
    case 6: g->cap_style = (uint8_t)val; break;
    case 7: g->join_style = (uint8_t)val; break;
    case 8: g->fill_style = (uint8_t)val; break;
    case 9: g->fill_rule = (uint8_t)val; break;
    case 10:
      if (g->tile)
        __bx_pixmap_unref(g->tile);
      g->tile = tile;
      tile->refs++;
      break;
    case 11:
      if (g->stipple)
        __bx_pixmap_unref(g->stipple);
      g->stipple = stip;
      stip->refs++;
      break;
    case 12: g->ts_x = (int16_t)val; break;
    case 13: g->ts_y = (int16_t)val; break;
    case 14: {
      bx_font *f = __bx_lookup(val, BX_RES_FONT);
      f->refs++;
      __bx_font_unref(g->font);
      g->font = f;
      break;
    }
    case 15: g->subwindow_mode = (uint8_t)val; break;
    case 16: g->graphics_exposures = (uint8_t)val; break;
    case 17: g->clip_x = (int16_t)val; break;
    case 18: g->clip_y = (int16_t)val; break;
    case 19:
      if (g->clip_mask)
        __bx_pixmap_unref(g->clip_mask);
      g->clip_mask = clip;
      if (clip)
        clip->refs++;
      free(g->clip_rects);
      g->clip_rects = NULL;
      g->nclip = -1;
      break;
    case 20: g->dash_offset = (uint16_t)val; break;
    case 21:
      if (g->dashes)
        g->dashes[0] = (uint8_t)val;
      else if ((g->dashes = malloc(1)))
        g->dashes[0] = (uint8_t)val;
      g->ndashes = g->dashes ? 1 : 0;
      break;
    case 22: g->arc_mode = (uint8_t)val; break;
    }
  }
  return 0;
}

static int popc(uint32_t m) {
  int n = 0;
  for (; m; m &= m - 1)
    n++;
  return n;
}

int __bx_CreateGC(bx_req *r, uint32_t *bad) {
  if (r->len < 16)
    return BX_BadLength;
  uint32_t cid = R32(r, 4), did = R32(r, 8), mask = R32(r, 12);
  if (mask & ~0x7fffffu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (r->len != 16 + 4 * (size_t)popc(mask))
    return BX_BadLength;
  if (!__bx_id_ok(r->c, cid)) {
    *bad = cid;
    return BX_BadIDChoice;
  }
  int err = 0;
  bx_drawable *d = __bx_drawable_get(r, did, &err);
  if (!d) {
    *bad = did;
    return err;
  }
  bx_gc *g = calloc(1, sizeof *g);
  if (!g)
    return BX_BadAlloc;
  g->r.id = cid;
  g->r.type = BX_RES_GC;
  g->r.owner = r->c;
  g->depth = d->depth ? d->depth : 24;
  gc_defaults(g);
  err = gc_change(r, g, mask, r->p + 16, r->len - 16, bad);
  if (err) {
    __bx_gc_free(g);
    return err;
  }
  if (__bx_add(&g->r) < 0) {
    __bx_gc_free(g);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_ChangeGC(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t cid = R32(r, 4), mask = R32(r, 8);
  if (mask & ~0x7fffffu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (r->len != 12 + 4 * (size_t)popc(mask))
    return BX_BadLength;
  bx_gc *g = __bx_lookup(cid, BX_RES_GC);
  if (!g) {
    *bad = cid;
    return BX_BadGC;
  }
  return gc_change(r, g, mask, r->p + 12, r->len - 12, bad);
}

int __bx_CopyGC(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t sid = R32(r, 4), did = R32(r, 8), mask = R32(r, 12);
  bx_gc *s = __bx_lookup(sid, BX_RES_GC);
  if (!s) {
    *bad = sid;
    return BX_BadGC;
  }
  bx_gc *d = __bx_lookup(did, BX_RES_GC);
  if (!d) {
    *bad = did;
    return BX_BadGC;
  }
  if (mask & ~0x7fffffu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (s->depth != d->depth)
    return BX_BadMatch;
  for (int bit = 0; bit < 23; bit++) {
    if (!(mask & (1u << bit)))
      continue;
    switch (bit) {
    case 0: d->function = s->function; break;
    case 1: d->plane_mask = s->plane_mask; break;
    case 2: d->fg = s->fg; break;
    case 3: d->bg = s->bg; break;
    case 4: d->line_width = s->line_width; break;
    case 5: d->line_style = s->line_style; break;
    case 6: d->cap_style = s->cap_style; break;
    case 7: d->join_style = s->join_style; break;
    case 8: d->fill_style = s->fill_style; break;
    case 9: d->fill_rule = s->fill_rule; break;
    case 10:
      if (d->tile)
        __bx_pixmap_unref(d->tile);
      d->tile = s->tile;
      if (d->tile)
        d->tile->refs++;
      break;
    case 11:
      if (d->stipple)
        __bx_pixmap_unref(d->stipple);
      d->stipple = s->stipple;
      if (d->stipple)
        d->stipple->refs++;
      break;
    case 12: d->ts_x = s->ts_x; break;
    case 13: d->ts_y = s->ts_y; break;
    case 14:
      if (s->font)
        s->font->refs++;
      __bx_font_unref(d->font);
      d->font = s->font;
      break;
    case 15: d->subwindow_mode = s->subwindow_mode; break;
    case 16: d->graphics_exposures = s->graphics_exposures; break;
    case 17: d->clip_x = s->clip_x; break;
    case 18: d->clip_y = s->clip_y; break;
    case 19:
      if (d->clip_mask)
        __bx_pixmap_unref(d->clip_mask);
      d->clip_mask = s->clip_mask;
      if (d->clip_mask)
        d->clip_mask->refs++;
      free(d->clip_rects);
      d->clip_rects = NULL;
      d->nclip = s->nclip;
      if (s->nclip > 0) {
        d->clip_rects = malloc(sizeof(bx_rect) * (size_t)s->nclip);
        if (d->clip_rects)
          memcpy(d->clip_rects, s->clip_rects, sizeof(bx_rect) * (size_t)s->nclip);
        else
          d->nclip = 0;
      }
      break;
    case 20: d->dash_offset = s->dash_offset; break;
    case 21: {
      uint8_t *nd = malloc((size_t)(s->ndashes ? s->ndashes : 1));
      if (nd) {
        memcpy(nd, s->dashes, (size_t)s->ndashes);
        free(d->dashes);
        d->dashes = nd;
        d->ndashes = s->ndashes;
      }
      break;
    }
    case 22: d->arc_mode = s->arc_mode; break;
    }
  }
  return 0;
}

int __bx_SetDashes(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t cid = R32(r, 4);
  int off = R16(r, 8), n = R16(r, 10);
  if (r->len != ((12 + (size_t)n + 3) & ~(size_t)3))
    return BX_BadLength;
  bx_gc *g = __bx_lookup(cid, BX_RES_GC);
  if (!g) {
    *bad = cid;
    return BX_BadGC;
  }
  if (n == 0) {
    *bad = 0;
    return BX_BadValue;
  }
  for (int i = 0; i < n; i++)
    if (r->p[12 + i] == 0) {
      *bad = 0;
      return BX_BadValue;
    }
  uint8_t *d = malloc((size_t)n);
  if (!d)
    return BX_BadAlloc;
  memcpy(d, r->p + 12, (size_t)n);
  free(g->dashes);
  g->dashes = d;
  g->ndashes = n;
  g->dash_offset = (uint16_t)off;
  return 0;
}

int __bx_SetClipRectangles(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len - 12) % 8)
    return BX_BadLength;
  int ordering = R8(r, 1);
  uint32_t cid = R32(r, 4);
  if (ordering > 3) {
    *bad = (uint32_t)ordering;
    return BX_BadValue;
  }
  bx_gc *g = __bx_lookup(cid, BX_RES_GC);
  if (!g) {
    *bad = cid;
    return BX_BadGC;
  }
  int n = (int)((r->len - 12) / 8);
  bx_rect *rs = malloc(sizeof *rs * (size_t)(n ? n : 1));
  if (!rs)
    return BX_BadAlloc;
  int k = 0;
  for (int i = 0; i < n; i++) {
    int x = (int16_t)R16(r, 12 + 8 * i), y = (int16_t)R16(r, 14 + 8 * i);
    int w = R16(r, 16 + 8 * i), h = R16(r, 18 + 8 * i);
    if (ordering >= 1 && k > 0) {
      bx_rect *p = &rs[k - 1];
      int bad_order = y < p->y1;
      if (ordering >= 2 && !bad_order && y >= p->y1 && y < p->y2)
        bad_order = y != p->y1 || y + h != p->y2 || x < p->x2;
      if (bad_order) {
        free(rs);
        return BX_BadMatch;
      }
    }
    if (w && h)
      rs[k++] = (bx_rect){x, y, x + w, y + h};
  }
  __bx_gc_set_clip(g, rs, k, (int16_t)R16(r, 8), (int16_t)R16(r, 10));
  return 0;
}

void __bx_gc_set_clip(bx_gc *g, bx_rect *rects, int n, int x, int y) {
  free(g->clip_rects);
  if (g->clip_mask)
    __bx_pixmap_unref(g->clip_mask);
  g->clip_mask = NULL;
  g->clip_rects = rects;
  g->nclip = n;
  g->clip_x = x;
  g->clip_y = y;
}

int __bx_FreeGC(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t cid = R32(r, 4);
  bx_gc *g = __bx_lookup(cid, BX_RES_GC);
  if (!g) {
    *bad = cid;
    return BX_BadGC;
  }
  __bx_remove(cid);
  __bx_gc_free(g);
  return 0;
}

/* ---- the drawing target ---- */

typedef bx_target target;   /* bx_internal.h */

static uint32_t depth_mask(int depth) { return depth >= 32 ? 0xffffffffu : (1u << depth) - 1; }

/* region of the set bits of a depth-1 pixmap, translated */
static void bitmap_region(bx_pixmap *m, int ox, int oy, bx_region *g) {
  __bx_region_init(g);
  for (int y = 0; y < m->d.height; y++) {
    const uint32_t *row = m->px + (size_t)y * m->d.width;
    int x = 0;
    while (x < m->d.width) {
      while (x < m->d.width && !(row[x] & 1))
        x++;
      int s = x;
      while (x < m->d.width && (row[x] & 1))
        x++;
      if (x > s) {
        bx_rect r = {s + ox, y + oy, x + ox, y + oy + 1};
        __bx_region_add(g, &r);
      }
    }
  }
  __bx_region_canon(g);
}

/* 0, or an error (BadMatch for InputOnly windows) */
static int target_init(target *t, bx_drawable *d, bx_gc *gc) {
  memset(t, 0, sizeof *t);
  t->d = d;
  t->gc = gc;
  t->dmask = depth_mask(d->depth);
  t->bx1 = t->by1 = 1 << 30;
  t->bx2 = t->by2 = -(1 << 30);
  __bx_region_init(&t->clip);
  if (!d->is_window) {
    bx_pixmap *p = (bx_pixmap *)d;
    t->px = p->px;
    t->stride = d->width;
    bx_rect r = {0, 0, d->width, d->height};
    __bx_region_add(&t->clip, &r);
  } else {
    bx_window *w = (bx_window *)d;
    if (w->cls == 2)
      return BX_BadMatch;
    bx_window *top = __bx_toplevel(w);
    if (!top || !top->host || !top->host->px)
      return 0;   /* the root, or no surface: nothing is drawn */
    t->host = top->host;
    __bx_host_offset(w, &t->hx, &t->hy);
    t->stride = t->host->pw;
    t->px = t->host->px + (ptrdiff_t)t->hy * t->stride + t->hx;
    if (__bx_visible_region(w, gc && gc->subwindow_mode == 1, &t->clip) < 0)
      return BX_BadAlloc;
    bx_rect hb = {-t->hx, -t->hy, t->host->pw - t->hx, t->host->ph - t->hy};
    __bx_region_intersect(&t->clip, &hb);
  }
  if (gc && gc->clip_mask) {
    bx_region m;
    bitmap_region(gc->clip_mask, gc->clip_x, gc->clip_y, &m);
    __bx_region_intersect_region(&t->clip, &m);
    __bx_region_free(&m);
  } else if (gc && gc->nclip >= 0) {
    bx_region m;
    __bx_region_init(&m);
    for (int i = 0; i < gc->nclip; i++) {
      bx_rect r = gc->clip_rects[i];
      r.x1 += gc->clip_x;
      r.x2 += gc->clip_x;
      r.y1 += gc->clip_y;
      r.y2 += gc->clip_y;
      __bx_region_add(&m, &r);
    }
    __bx_region_canon(&m);
    __bx_region_intersect_region(&t->clip, &m);
    __bx_region_free(&m);
  }
  __bx_region_canon(&t->clip);
  return 0;
}

static void target_done(target *t) {
  if (t->host && t->bx1 < t->bx2 && t->by1 < t->by2)
    __bx_host_damage(t->host, t->bx1 + t->hx, t->by1 + t->hy, t->bx2 + t->hx, t->by2 + t->hy);
  if (__bx_ndamage && !t->d->is_window && t->bx1 < t->bx2 && t->by1 < t->by2) {
    bx_rect r = {t->bx1, t->by1, t->bx2, t->by2};
    __bx_damage_pixmap(t->d, &r);
  }
  __bx_region_free(&t->clip);
}

static inline uint32_t rop(int f, uint32_t s, uint32_t d) {
  switch (f) {
  case 0: return 0;
  case 1: return s & d;
  case 2: return s & ~d;
  case 3: return s;
  case 4: return ~s & d;
  case 5: return d;
  case 6: return s ^ d;
  case 7: return s | d;
  case 8: return ~(s | d);
  case 9: return ~s ^ d;
  case 10: return ~d;
  case 11: return s | ~d;
  case 12: return ~s;
  case 13: return ~s | d;
  case 14: return ~(s & d);
  default: return ~0u;
  }
}

static inline uint32_t tile_px(bx_pixmap *p, int x, int y) {
  int w = p->d.width, h = p->d.height;
  int tx = x % w, ty = y % h;
  if (tx < 0)
    tx += w;
  if (ty < 0)
    ty += h;
  return p->px[(size_t)ty * w + tx];
}

/* source pixel for fill style at (x,y); returns 0 if nothing is drawn */
static inline int fill_src(const bx_gc *g, int x, int y, uint32_t *src) {
  switch (g->fill_style) {
  case 1:   /* Tiled */
    if (g->tile) {
      *src = tile_px(g->tile, x - g->ts_x, y - g->ts_y);
      return 1;
    }
    *src = g->fg;
    return 1;
  case 2:   /* Stippled */
    if (!g->stipple || (tile_px(g->stipple, x - g->ts_x, y - g->ts_y) & 1)) {
      *src = g->fg;
      return 1;
    }
    return 0;
  case 3:   /* OpaqueStippled */
    *src = !g->stipple || (tile_px(g->stipple, x - g->ts_x, y - g->ts_y) & 1) ? g->fg : g->bg;
    return 1;
  default:
    *src = g->fg;
    return 1;
  }
}

static inline void bbox(target *t, int x1, int y1, int x2, int y2) {
  if (x1 < t->bx1)
    t->bx1 = x1;
  if (y1 < t->by1)
    t->by1 = y1;
  if (x2 > t->bx2)
    t->bx2 = x2;
  if (y2 > t->by2)
    t->by2 = y2;
}

/* writes span [x1,x2) of row y with the GC (solid_only: ignore fill style) */
static void span(target *t, int y, int x1, int x2, int solid_only) {
  if (x1 >= x2 || !t->px)
    return;
  const bx_gc *g = t->gc;
  uint32_t pm = g->plane_mask & t->dmask;
  for (int i = 0; i < t->clip.n; i++) {
    const bx_rect *c = &t->clip.r[i];
    if (y < c->y1)
      break;   /* banded: later rectangles are lower */
    if (y >= c->y2)
      continue;
    int a = x1 > c->x1 ? x1 : c->x1, b = x2 < c->x2 ? x2 : c->x2;
    if (a >= b)
      continue;
    bbox(t, a, y, b, y + 1);
    uint32_t *row = t->px + (ptrdiff_t)y * t->stride;
    if ((solid_only || g->fill_style == 0) && g->function == 3 && pm == t->dmask) {
      uint32_t v = g->fg & t->dmask;
      for (int x = a; x < b; x++)
        row[x] = v;
      continue;
    }
    for (int x = a; x < b; x++) {
      uint32_t s;
      if (solid_only)
        s = g->fg;
      else if (!fill_src(g, x, y, &s))
        continue;
      uint32_t d = row[x];
      row[x] = ((rop(g->function, s, d) & pm) | (d & ~pm)) & t->dmask;
    }
  }
}

/* one pixel with an explicit source value (images, copies) */
static inline void put_px(target *t, uint32_t *p, uint32_t s) {
  const bx_gc *g = t->gc;
  uint32_t pm = g->plane_mask & t->dmask;
  uint32_t d = *p;
  *p = ((rop(g->function, s, d) & pm) | (d & ~pm)) & t->dmask;
}

void __bx_fill_window(bx_window *w, const bx_rect *r, int n, uint32_t pixel, bx_pixmap *tile, int tx, int ty) {
  bx_window *top = __bx_toplevel(w);
  if (!top || !top->host || !top->host->px)
    return;
  bx_host *h = top->host;
  int ox, oy;
  __bx_host_offset(w, &ox, &oy);
  uint32_t m = depth_mask(w->d.depth);
  for (int i = 0; i < n; i++) {
    int x1 = r[i].x1 + ox, y1 = r[i].y1 + oy, x2 = r[i].x2 + ox, y2 = r[i].y2 + oy;
    if (x1 < 0)
      x1 = 0;
    if (y1 < 0)
      y1 = 0;
    if (x2 > h->pw)
      x2 = h->pw;
    if (y2 > h->ph)
      y2 = h->ph;
    if (x1 >= x2 || y1 >= y2)
      continue;
    for (int y = y1; y < y2; y++) {
      uint32_t *row = h->px + (size_t)y * h->pw;
      if (tile)
        for (int x = x1; x < x2; x++)
          row[x] = tile_px(tile, x - ox - tx, y - oy - ty) & m;
      else
        for (int x = x1; x < x2; x++)
          row[x] = pixel & m;
    }
    __bx_host_damage(h, x1, y1, x2, y2);
  }
}

/* common prologue of drawing requests: drawable + GC */
static int draw_begin(bx_req *r, target *t, uint32_t *bad, int need_len) {
  if (r->len < (size_t)need_len)
    return BX_BadLength;
  return __bx_draw_begin(r, t, R32(r, 4), R32(r, 8), bad);
}

/* ---- rectangles ---- */

static void fill_rect(target *t, int x, int y, int w, int h) {
  if (w <= 0 || h <= 0)
    return;
  for (int yy = y; yy < y + h; yy++)
    span(t, yy, x, x + w, 0);
}

int __bx_PolyFillRectangle(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len - 12) % 8)
    return BX_BadLength;
  target t;
  int err = draw_begin(r, &t, bad, 12);
  if (err)
    return err;
  for (size_t o = 12; o + 8 <= r->len; o += 8)
    fill_rect(&t, (int16_t)R16(r, o), (int16_t)R16(r, o + 2), R16(r, o + 4), R16(r, o + 6));
  target_done(&t);
  return 0;
}

/* ---- zero-width lines ---- */

/* the dash state for a line walk */
typedef struct dashwalk {
  const bx_gc *g;
  int idx, left;   /* current dash and pixels left in it */
} dashwalk;

static void dash_init(dashwalk *dw, const bx_gc *g) {
  dw->g = g;
  dw->idx = 0;
  int n = g->ndashes ? g->ndashes : 1;
  int total = 0;
  for (int i = 0; i < n; i++)
    total += g->dashes ? g->dashes[i] : 4;
  if (n & 1)
    total *= 2;
  int off = total ? g->dash_offset % total : 0;
  dw->left = g->dashes ? g->dashes[0] : 4;
  while (off > 0) {
    if (off >= dw->left) {
      off -= dw->left;
      dw->idx++;
      dw->left = g->dashes ? g->dashes[dw->idx % n] : 4;
    } else {
      dw->left -= off;
      off = 0;
    }
  }
}

/* 1: draw with fg, 2: draw with bg (DoubleDash), 0: skip; advances */
static int dash_step(dashwalk *dw) {
  int n = dw->g->ndashes ? dw->g->ndashes : 1;
  int on = (dw->idx & 1) == 0;
  if (--dw->left <= 0) {
    dw->idx++;
    dw->left = dw->g->dashes ? dw->g->dashes[dw->idx % n] : 4;
  }
  if (on)
    return 1;
  return dw->g->line_style == 2 ? 2 : 0;
}

static void plot(target *t, int x, int y, dashwalk *dw) {
  if (dw && t->gc->line_style != 0) {
    int k = dash_step(dw);
    if (!k)
      return;
    if (k == 2) {
      uint32_t fg = t->gc->fg;
      t->gc->fg = t->gc->bg;
      span(t, y, x, x + 1, 0);
      t->gc->fg = fg;
      return;
    }
  }
  span(t, y, x, x + 1, 0);
}

/* Bresenham from (x1,y1) to (x2,y2); the last point only when `last`. Ties
 * (the line passing exactly between two pixels) step on the minor axis, in
 * every octant: the choice the reference server makes (tests/bx). */
static void thin_line(target *t, int x1, int y1, int x2, int y2, int last, dashwalk *dw) {
  int dx = x2 - x1, dy = y2 - y1;
  int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
  int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
  if (adx >= ady) {
    int e = -adx;   /* doubled error relative to the half */
    int y = y1;
    for (int i = 0; i <= adx; i++) {
      if (i == adx && !last)
        break;
      plot(t, x1 + i * sx, y, dw);
      e += 2 * ady;
      if (e >= 0) {
        y += sy;
        e -= 2 * adx;
      }
    }
  } else {
    int e = -ady;
    int x = x1;
    for (int i = 0; i <= ady; i++) {
      if (i == ady && !last)
        break;
      plot(t, x, y1 + i * sy, dw);
      e += 2 * adx;
      if (e >= 0) {
        x += sx;
        e -= 2 * ady;
      }
    }
  }
}

/* ---- polygon fill (pixel-centre sampling) ---- */

typedef struct pt {
  double x, y;
} pt;

/* fills polygon(s): `n` points, contours split where `breaks` says (NULL:
 * one contour); rule 0 EvenOdd, 1 Winding. Spans go to `emit` */
typedef void (*span_fn)(void *ctx, int y, int x1, int x2);

static int cmp_dbl(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return x < y ? -1 : x > y;
}

typedef struct xing {
  double x;
  int dir;
} xing;

static int cmp_xing(const void *a, const void *b) {
  double x = ((const xing *)a)->x, y = ((const xing *)b)->x;
  return x < y ? -1 : x > y;
}

static void poly_fill(const pt *p, const int *cstart, int ncont, int rule, span_fn emit, void *ctx) {
  int n = cstart[ncont];
  if (n < 3)
    return;
  double miny = p[0].y, maxy = p[0].y;
  for (int i = 1; i < n; i++) {
    if (p[i].y < miny)
      miny = p[i].y;
    if (p[i].y > maxy)
      maxy = p[i].y;
  }
  int y0 = (int)floor(miny), y1 = (int)ceil(maxy);
  if (y0 < -32768)
    y0 = -32768;
  if (y1 > 98304)
    y1 = 98304;
  xing *xs = malloc(sizeof *xs * (size_t)n);
  if (!xs)
    return;
  for (int y = y0; y <= y1; y++) {
    double yc = y;
    int m = 0;
    for (int c = 0; c < ncont; c++) {
      int s = cstart[c], e = cstart[c + 1];
      for (int i = s; i < e; i++) {
        const pt *a = &p[i], *b = &p[i + 1 < e ? i + 1 : s];
        if (a->y == b->y)
          continue;
        int dir = b->y > a->y ? 1 : -1;
        double lo = dir > 0 ? a->y : b->y, hi = dir > 0 ? b->y : a->y;
        if (yc < lo || yc >= hi)
          continue;
        xs[m].x = a->x + (yc - a->y) * (b->x - a->x) / (b->y - a->y);
        xs[m].dir = dir;
        m++;
      }
    }
    if (m < 2)
      continue;
    qsort(xs, (size_t)m, sizeof *xs, cmp_xing);
    if (rule == 0) {
      for (int i = 0; i + 1 < m; i += 2) {
        int xa = (int)ceil(xs[i].x), xb = (int)ceil(xs[i + 1].x);
        if (xa < xb)
          emit(ctx, y, xa, xb);
      }
    } else {
      int wind = 0;
      for (int i = 0; i + 1 < m; i++) {
        wind += xs[i].dir;
        if (wind != 0) {
          int xa = (int)ceil(xs[i].x), xb = (int)ceil(xs[i + 1].x);
          if (xa < xb)
            emit(ctx, y, xa, xb);
        }
      }
    }
  }
  free(xs);
}

static void emit_target(void *ctx, int y, int x1, int x2) { span((target *)ctx, y, x1, x2, 0); }

/* a coverage mask: spans are first collected (so overlapping pieces of one
 * wide line or arc are drawn once) */
typedef struct mask {
  int x0, y0, w, h;
  uint8_t parts;   /* DoubleDash: round caps are half discs, leaving the dash before alone */
  uint8_t v;       /* what is written: 1 foreground, 2 background (DoubleDash) */
  uint8_t *m;
} mask;

static int mask_init(mask *k, int x0, int y0, int x1, int y1) {
  k->v = 1;
  k->parts = 0;
  if (x0 < -32768)
    x0 = -32768;
  if (y0 < -32768)
    y0 = -32768;
  if (x1 > 98304)
    x1 = 98304;
  if (y1 > 98304)
    y1 = 98304;
  k->x0 = x0;
  k->y0 = y0;
  k->w = x1 - x0;
  k->h = y1 - y0;
  if (k->w <= 0 || k->h <= 0) {
    k->m = NULL;
    return 0;
  }
  if ((size_t)k->w * (size_t)k->h > (64u << 20)) {
    k->m = NULL;
    return -1;
  }
  k->m = calloc((size_t)k->w * (size_t)k->h, 1);
  return k->m ? 0 : -1;
}

static void emit_mask(void *ctx, int y, int x1, int x2) {
  mask *k = ctx;
  if (y < k->y0 || y >= k->y0 + k->h)
    return;
  if (x1 < k->x0)
    x1 = k->x0;
  if (x2 > k->x0 + k->w)
    x2 = k->x0 + k->w;
  if (x1 < x2)
    memset(k->m + (size_t)(y - k->y0) * k->w + (x1 - k->x0), k->v, (size_t)(x2 - x1));
}

static void mask_spans(target *t, const mask *k, uint8_t v) {
  for (int y = 0; y < k->h; y++) {
    const uint8_t *row = k->m + (size_t)y * k->w;
    int x = 0;
    while (x < k->w) {
      while (x < k->w && row[x] != v)
        x++;
      int s = x;
      while (x < k->w && row[x] == v)
        x++;
      if (x > s)
        span(t, y + k->y0, s + k->x0, x + k->x0, 0);
    }
  }
}

static void mask_draw(target *t, mask *k) {
  if (!k->m)
    return;
  if (t->gc->line_style == 2) {   /* DoubleDash: what was drawn last is on top */
    uint32_t fg = t->gc->fg;
    t->gc->fg = t->gc->bg;
    mask_spans(t, k, 2);
    t->gc->fg = fg;
  }
  mask_spans(t, k, 1);
  free(k->m);
  k->m = NULL;
}

/* ---- wide lines ---- */

static void fill_quad(mask *k, pt a, pt b, pt c, pt d) {
  pt q[4] = {a, b, c, d};
  int cs[2] = {0, 4};
  poly_fill(q, cs, 1, 1, emit_mask, k);
}

static void fill_circle(mask *k, double cx, double cy, double rad) {
  int y0 = (int)floor(cy - rad - 1), y1 = (int)ceil(cy + rad + 1);
  for (int y = y0; y <= y1; y++) {
    double dy = y - cy;
    double h = rad * rad - dy * dy;
    if (h < 0)
      continue;
    double s = sqrt(h);
    int xa = (int)ceil(cx - s), xb = (int)ceil(cx + s);
    if (xa == xb && s == 0 && dy < 0 && xa == cx)
      xb = xa + 1;
    if (xa < xb)
      emit_mask(k, y, xa, xb);
  }
}

/* the part of a disc within up to two half planes through its centre, given
 * by the directions into them */
static void fill_sector(mask *k, double cx, double cy, double rad, pt a, pt b) {
  int y0 = (int)floor(cy - rad - 1), y1 = (int)ceil(cy + rad + 1);
  for (int y = y0; y <= y1; y++) {
    double dy = y - cy, h = rad * rad - dy * dy;
    if (h < 0)
      continue;
    double lo = -sqrt(h), hi = -lo;
    for (int i = 0; i < 2; i++) {
      pt n = i ? b : a;
      if (n.x > 0)
        lo = fmax(lo, -n.y * dy / n.x);
      else if (n.x < 0)
        hi = fmin(hi, -n.y * dy / n.x);
      else if (n.y * dy < 0)
        hi = lo;
    }
    int xa = (int)ceil(cx + lo), xb = (int)ceil(cx + hi);
    if (xa < xb)
      emit_mask(k, y, xa, xb);
  }
}

/* one wide segment with its caps (cap: 1 Butt, 2 Round, 3 Projecting;
 * CapNotLast acts as Butt for wide lines) */
static void wide_segment(mask *k, double x1, double y1, double x2, double y2, double hw, int cap1, int cap2) {
  double dx = x2 - x1, dy = y2 - y1;
  double len = sqrt(dx * dx + dy * dy);
  if (len == 0) {
    if (cap1 == 2)
      fill_circle(k, x1, y1, hw);
    else if (cap1 == 3) {
      pt a = {x1 - hw, y1 - hw}, b = {x1 + hw, y1 - hw}, c = {x1 + hw, y1 + hw}, d = {x1 - hw, y1 + hw};
      fill_quad(k, a, b, c, d);
    }
    return;
  }
  double ux = dx / len, uy = dy / len;
  double nx = -uy * hw, ny = ux * hw;
  double e1 = cap1 == 3 ? hw : 0, e2 = cap2 == 3 ? hw : 0;
  double ax = x1 - ux * e1, ay = y1 - uy * e1, bx = x2 + ux * e2, by = y2 + uy * e2;
  pt a = {ax + nx, ay + ny}, b = {bx + nx, by + ny}, c = {bx - nx, by - ny}, d = {ax - nx, ay - ny};
  fill_quad(k, a, b, c, d);
  /* only the outer half, not to paint over the dash before */
  pt back = {-ux, -uy}, ahead = {ux, uy};
  if (cap1 == 2 && k->parts)
    fill_sector(k, x1, y1, hw, back, back);
  else if (cap1 == 2)
    fill_circle(k, x1, y1, hw);
  if (cap2 == 2 && k->parts)
    fill_sector(k, x2, y2, hw, ahead, ahead);
  else if (cap2 == 2)
    fill_circle(k, x2, y2, hw);
}

/* the join at p1 between segments p0->p1 and p1->p2 */
static void wide_join(mask *k, pt p0, pt p1, pt p2, double hw, int join) {
  double ax = p1.x - p0.x, ay = p1.y - p0.y, bx = p2.x - p1.x, by = p2.y - p1.y;
  double la = sqrt(ax * ax + ay * ay), lb = sqrt(bx * bx + by * by);
  if (la == 0 || lb == 0)
    return;
  if (join == 1) {   /* Round */
    fill_circle(k, p1.x, p1.y, hw);
    return;
  }
  ax /= la;
  ay /= la;
  bx /= lb;
  by /= lb;
  double cross = ax * by - ay * bx;
  if (fabs(cross) < 1e-12)
    return;
  /* the outer side */
  double s = cross > 0 ? -1 : 1;
  pt oa = {p1.x + s * -ay * hw, p1.y + s * ax * hw};
  pt ob = {p1.x + s * -by * hw, p1.y + s * bx * hw};
  if (join == 0) {   /* Miter, unless the miter is too long (limit 11 degrees) */
    double cosang = -(ax * bx + ay * by);
    double ang = acos(cosang < -1 ? -1 : cosang > 1 ? 1 : cosang);
    if (ang > 11.0 * 3.14159265358979323846 / 180.0) {
      /* intersection of the two outer edges */
      double t = ((ob.x - oa.x) * by - (ob.y - oa.y) * bx) / (ax * by - ay * bx);
      pt m = {oa.x + ax * t, oa.y + ay * t};
      fill_quad(k, p1, oa, m, ob);
      return;
    }
  }
  pt tri[4] = {p1, oa, ob, p1};
  fill_quad(k, tri[0], tri[1], tri[2], tri[3]);
}

/* dashes of wide lines, measured along the line */
typedef struct wdash {
  const bx_gc *g;
  int idx;
  double left;
} wdash;

static void wdash_init(wdash *d, const bx_gc *g) {
  dashwalk w;
  dash_init(&w, g);
  d->g = g;
  d->idx = w.idx;
  d->left = w.left;
}

/* One segment; cap for the ends of dashes inside it, cap1 and cap2 for a dash
 * that runs into its first or last point. Returns the parity of the dash that
 * goes on past the end, -1 when a dash ends there, -2 when less than a unit
 * was left of it. */
static int wide_dashed(mask *k, double x1, double y1, double x2, double y2, double hw, int cap, int cap1,
                        int cap2, wdash *d) {
  double len = sqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1));
  int nd = d->g->ndashes ? d->g->ndashes : 1, ended = 0;
  for (double s = 0; s < len;) {
    double run = d->left;
    if (run <= 0)
      run = 1;
    if (s + run > len)
      run = len - s;
    int on = (d->idx & 1) == 0;
    if (on || d->g->line_style == 2) {
      k->v = on ? 1 : 2;
      double a = s / len, b = (s + run) / len;
      wide_segment(k, x1 + (x2 - x1) * a, y1 + (y2 - y1) * a, x1 + (x2 - x1) * b, y1 + (y2 - y1) * b, hw,
                   s == 0 ? cap1 : cap, s + run >= len ? cap2 : cap);
    }
    s += run;
    d->left -= run;
    ended = d->left <= 1e-9;
    if (ended) {
      d->idx++;
      d->left = d->g->dashes ? d->g->dashes[d->idx % nd] : 4;
    }
  }
  /* the reference server counts the dash used up in whole units, rounded up */
  d->left = floor(d->left + 1e-9);
  if (d->left <= 0) {
    d->idx++;
    d->left = d->g->dashes ? d->g->dashes[d->idx % nd] : 4;
    return -2;
  }
  return ended ? -1 : d->idx & 1;
}

/* draws a polyline of n points (closed when first == last) with the GC's
 * width, caps, joins, and dashes */
static void draw_polyline(target *t, const int *xy, int n, int segments_only) {
  const bx_gc *g = t->gc;
  if (n <= 0)
    return;
  if (g->line_width == 0) {
    dashwalk dw;
    dash_init(&dw, g);
    if (segments_only) {
      for (int i = 0; i + 1 < n; i += 2) {
        dashwalk d1;
        dash_init(&d1, g);
        thin_line(t, xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], g->cap_style != 0, &d1);
      }
      return;
    }
    if (n == 1) {
      plot(t, xy[0], xy[1], &dw);
      return;
    }
    int closed = n > 2 && xy[0] == xy[2 * n - 2] && xy[1] == xy[2 * n - 1];
    for (int i = 0; i + 1 < n; i++) {
      int last = i + 2 == n && !closed && g->cap_style != 0;
      thin_line(t, xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], last, &dw);
    }
    return;
  }
  /* wide lines: collect coverage, then draw once */
  double hw = g->line_width / 2.0;
  int minx = xy[0], maxx = xy[0], miny = xy[1], maxy = xy[1];
  for (int i = 1; i < n; i++) {
    if (xy[2 * i] < minx)
      minx = xy[2 * i];
    if (xy[2 * i] > maxx)
      maxx = xy[2 * i];
    if (xy[2 * i + 1] < miny)
      miny = xy[2 * i + 1];
    if (xy[2 * i + 1] > maxy)
      maxy = xy[2 * i + 1];
  }
  int pad = g->line_width * (g->join_style == 0 ? 6 : 2) + 2;   /* a miter reaches 5.2 widths out */
  mask k;
  if (mask_init(&k, minx - pad, miny - pad, maxx + pad + 1, maxy + pad + 1) < 0 || !k.m)
    return;
  int cap = g->cap_style == 0 ? 1 : g->cap_style;
  k.parts = g->line_style == 2;
  if (segments_only) {
    for (int i = 0; i + 1 < n; i += 2) {
      if (g->line_style != 0) {
        wdash d;
        wdash_init(&d, g);
        wide_dashed(&k, xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], hw, g->line_style == 2 ? 1 : cap,
                    cap, cap, &d);
      } else {
        wide_segment(&k, xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], hw, cap, cap);
      }
    }
    mask_draw(t, &k);
    return;
  }
  /* repeated points have no direction: they neither end nor join anything */
  int *up = malloc(sizeof(int) * 2 * (size_t)n), m = 0;
  if (!up) {
    free(k.m);
    return;
  }
  for (int i = 0; i < n; i++)
    if (!m || xy[2 * i] != up[2 * m - 2] || xy[2 * i + 1] != up[2 * m - 1]) {
      up[2 * m] = xy[2 * i];
      up[2 * m++ + 1] = xy[2 * i + 1];
    }
  xy = up;
  n = m;
  int closed = n > 2 && xy[0] == xy[2 * n - 2] && xy[1] == xy[2 * n - 1];
  wdash d0;
  wdash_init(&d0, g);
  if (n == 1) {
    int on = g->line_style == 0 || !(d0.idx & 1);
    k.v = on ? 1 : 2;
    if (on || g->line_style == 2)
      wide_segment(&k, xy[0], xy[1], xy[0], xy[1], hw, cap, cap);
  } else if (g->line_style != 0) {
    /* the pattern runs on across the joints: a dash that goes round one is
     * joined there, the others get caps */
    wdash d;
    wdash_init(&d, g);
    int in = g->line_style == 2 ? 1 : cap;   /* the dashes of DoubleDash meet with CapButt */
    int first = d.idx & 1, fresh = 0, joint = -1;   /* the parity of the dash round the joint before */
    for (int i = 0; i + 1 < n; i++) {
      const int *p = xy + 2 * i;
      int last = i + 2 == n;
      int next = wide_dashed(&k, p[0], p[1], p[2], p[3], hw, in, (i == 0 && !closed) || fresh ? cap : 1,
                             last && !closed ? cap : 1, &d);
      fresh = next == -2 && in == 2;   /* only round caps, as on the reference server */
      pt a = {p[0], p[1]}, b = {p[2], p[3]};
      if (joint >= 0) {   /* over both of its segments */
        pt z = {p[-2], p[-1]};
        k.v = joint ? 2 : 1;
        wide_join(&k, z, a, b, hw, g->join_style);
      }
      joint = g->line_style == 2 ? d.idx & 1 : next == 0 ? 0 : -1;
      if (last && closed && joint >= 0 && (next == first || g->line_style == 2)) {
        pt c = {xy[2], xy[3]};
        k.v = joint ? 2 : 1;
        wide_join(&k, a, b, c, hw, g->join_style);
      }
    }
  } else {
    for (int i = 0; i + 1 < n; i++) {
      int c1 = i == 0 && !closed ? cap : 1, c2 = i + 2 == n && !closed ? cap : 1;
      wide_segment(&k, xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], hw, c1, c2);
    }
    for (int i = 1; i + 1 < n; i++) {
      pt a = {xy[2 * i - 2], xy[2 * i - 1]}, b = {xy[2 * i], xy[2 * i + 1]}, c = {xy[2 * i + 2], xy[2 * i + 3]};
      wide_join(&k, a, b, c, hw, g->join_style);
    }
    if (closed && n > 2) {
      pt a = {xy[2 * n - 4], xy[2 * n - 3]}, b = {xy[0], xy[1]}, c = {xy[2], xy[3]};
      wide_join(&k, a, b, c, hw, g->join_style);
    }
  }
  free(up);
  mask_draw(t, &k);
}

/* reads n points (relative when mode 1) */
static int *read_points(bx_req *r, size_t off, int n, int relative) {
  int *xy = malloc(sizeof(int) * 2 * (size_t)(n ? n : 1));
  if (!xy)
    return NULL;
  for (int i = 0; i < n; i++) {
    int x = (int16_t)R16(r, off + 4 * i), y = (int16_t)R16(r, off + 4 * i + 2);
    if (relative && i > 0) {
      x += xy[2 * i - 2];
      y += xy[2 * i - 1];
    }
    xy[2 * i] = x;
    xy[2 * i + 1] = y;
  }
  return xy;
}

int __bx_PolyPoint(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len - 12) % 4)
    return BX_BadLength;
  int mode = R8(r, 1);
  if (mode > 1) {
    *bad = (uint32_t)mode;
    return BX_BadValue;
  }
  target t;
  int err = draw_begin(r, &t, bad, 12);
  if (err)
    return err;
  int n = (int)((r->len - 12) / 4);
  int *xy = read_points(r, 12, n, mode);
  if (xy)
    for (int i = 0; i < n; i++)
      span(&t, xy[2 * i + 1], xy[2 * i], xy[2 * i] + 1, 1);
  free(xy);
  target_done(&t);
  return xy ? 0 : BX_BadAlloc;
}

int __bx_PolyLine(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len - 12) % 4)
    return BX_BadLength;
  int mode = R8(r, 1);
  if (mode > 1) {
    *bad = (uint32_t)mode;
    return BX_BadValue;
  }
  target t;
  int err = draw_begin(r, &t, bad, 12);
  if (err)
    return err;
  int n = (int)((r->len - 12) / 4);
  int *xy = read_points(r, 12, n, mode);
  if (xy)
    draw_polyline(&t, xy, n, 0);
  free(xy);
  target_done(&t);
  return xy ? 0 : BX_BadAlloc;
}

int __bx_PolySegment(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len - 12) % 8)
    return BX_BadLength;
  target t;
  int err = draw_begin(r, &t, bad, 12);
  if (err)
    return err;
  int n = (int)((r->len - 12) / 4);
  int *xy = read_points(r, 12, n, 0);
  if (xy)
    draw_polyline(&t, xy, n, 1);
  free(xy);
  target_done(&t);
  return xy ? 0 : BX_BadAlloc;
}

int __bx_PolyRectangle(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len - 12) % 8)
    return BX_BadLength;
  target t;
  int err = draw_begin(r, &t, bad, 12);
  if (err)
    return err;
  for (size_t o = 12; o + 8 <= r->len; o += 8) {
    int x = (int16_t)R16(r, o), y = (int16_t)R16(r, o + 2), w = R16(r, o + 4), h = R16(r, o + 6);
    if (t.gc->line_width == 0 && t.gc->line_style == 0) {
      if (w == 0 && h == 0)
        continue;   /* a closed path of no length: nothing, as the reference server */
      /* each pixel of the outline once */
      span(&t, y, x, x + w + 1, 0);
      if (h > 0)
        span(&t, y + h, x, x + w + 1, 0);
      for (int yy = y + 1; yy < y + h; yy++) {
        span(&t, yy, x, x + 1, 0);
        if (w > 0)
          span(&t, yy, x + w, x + w + 1, 0);
      }
    } else {
      int xy[10] = {x, y, x + w, y, x + w, y + h, x, y + h, x, y};
      draw_polyline(&t, xy, 5, 0);
    }
  }
  target_done(&t);
  return 0;
}

int __bx_FillPoly(bx_req *r, uint32_t *bad) {
  if (r->len < 16 || (r->len - 16) % 4)
    return BX_BadLength;
  int shape = R8(r, 12), mode = R8(r, 13);
  if (shape > 2) {
    *bad = (uint32_t)shape;
    return BX_BadValue;
  }
  if (mode > 1) {
    *bad = (uint32_t)mode;
    return BX_BadValue;
  }
  target t;
  int err = draw_begin(r, &t, bad, 16);
  if (err)
    return err;
  int n = (int)((r->len - 16) / 4);
  int *xy = read_points(r, 16, n, mode);
  pt *p = malloc(sizeof *p * (size_t)(n + 1));
  if (xy && p && n >= 3) {
    for (int i = 0; i < n; i++) {
      p[i].x = xy[2 * i];
      p[i].y = xy[2 * i + 1];
    }
    int cs[2] = {0, n};
    poly_fill(p, cs, 1, t.gc->fill_rule, emit_target, &t);
  }
  free(xy);
  free(p);
  target_done(&t);
  return 0;
}

/* ---- arcs ---- */

#define PI 3.14159265358979323846

/* is the angle of point (dx,dy) from the centre (y up) within [a1, a1+a2]?
 * Angles are in 64ths of a degree, measured on the ellipse's own scale. */
static int in_angle(double dx, double dy, double rx, double ry, int a1, int a2) {
  if (a2 >= 360 * 64 || a2 <= -360 * 64)
    return 1;
  double ang = atan2(-dy / (ry ? ry : 1), dx / (rx ? rx : 1)) * 180.0 / PI * 64.0;
  double s = a1, e = (double)a1 + a2;
  if (s > e) {
    double tmp = s;
    s = e;
    e = tmp;
  }
  while (ang < s)
    ang += 360 * 64;
  while (ang > s + 360 * 64)
    ang -= 360 * 64;
  return ang <= e;
}

static void arc_fill(mask *k, int x, int y, int w, int h, int a1, int a2, int mode) {
  double cx = x + w / 2.0, cy = y + h / 2.0, rx = w / 2.0, ry = h / 2.0;
  if (rx <= 0 || ry <= 0)
    return;
  double c1x = 0, c1y = 0, c2x = 0, c2y = 0;
  if (mode == 0) {   /* Chord: the endpoints */
    double t1 = a1 / 64.0 * PI / 180.0, t2 = (a1 + a2) / 64.0 * PI / 180.0;
    c1x = cx + rx * cos(t1);
    c1y = cy - ry * sin(t1);
    c2x = cx + rx * cos(t2);
    c2y = cy - ry * sin(t2);
  }
  int full = a2 >= 360 * 64 || a2 <= -360 * 64;
  for (int yy = y; yy <= y + h; yy++) {
    double py = yy - cy;
    double f = 1 - (py * py) / (ry * ry);
    if (f < 0)
      continue;
    double sx = rx * sqrt(f);
    int xa = (int)ceil(cx - sx), xb = (int)ceil(cx + sx);
    if (xa == xb && sx == 0 && py < 0 && xa == cx)
      xb = xa + 1;   /* the top point: on a horizontal tangent with the inside below */
    if (full) {
      emit_mask(k, yy, xa, xb);
      continue;
    }
    for (int xx = xa; xx < xb; xx++) {
      double px = xx - cx;
      int inside;
      if (mode == 1) {
        inside = in_angle(px, py, rx, ry, a1, a2);
      } else {
        /* chord: on the arc's side of the line through the endpoints */
        double side = (c2x - c1x) * (yy - c1y) - (c2y - c1y) * (xx - c1x);
        double mid = (a1 + a2 / 2.0) / 64.0 * PI / 180.0;
        double mx = cx + rx * cos(mid), my = cy - ry * sin(mid);
        double ref = (c2x - c1x) * (my - c1y) - (c2y - c1y) * (mx - c1x);
        inside = (side >= 0) == (ref >= 0);
      }
      if (inside)
        emit_mask(k, yy, xx, xx + 1);
    }
  }
}

/* the nearest value of the form base + n (n an integer) to v, the smaller
 * one (nearer the centre) on a tie */
static double grid_nearest(double v, double base) { return base + fmax(0, ceil(v - base - 0.5)); }

/* The pixel of a quadrant's path (qx, qy: from the top to the horizontal axis)
 * at which an arc begins or ends: by column where the ellipse is flat, by row
 * where it is steep, -1 before the first. Measured on the reference server. */
static void thin_event(const double *qx, const double *qy, int n, int w, int h, double fx, double fy, int angle,
                       int *out) {
  int a = angle % (180 * 64);
  if (a < 0)
    a += 180 * 64;
  double t = a / 64.0 * PI / 180.0;
  int i = 0;
  if (a >= 45 * 64 && a < 135 * 64) {
    double c = floor((w + 1) / 2.0 * fabs(cos(t))) - fx;
    if (c < 0) {
      *out = -1;
      return;
    }
    while (i < n - 1 && qx[i] < c)
      i++;
  } else {
    double c = floor(h / 2.0 * sin(t)) + fy;
    while (i < n - 1 && qy[i] > c)
      i++;
  }
  *out = i;
}

/* the point (dx, dy) of the first quadrant, mirrored into quadrant m */
static void thin_put(mask *k, double cx, double cy, double dx, double dy, int m) {
  int px = (int)lround(m == 1 || m == 2 ? cx - dx : cx + dx), py = (int)lround(m < 2 ? cy - dy : cy + dy);
  emit_mask(k, py, px, px + 1);
}

/* An arc of no width or no height: a line (or a strip lw wide) as far as the
 * angles reach. */
static void arc_flat(mask *k, int x, int y, int w, int h, int a1, int a2, int lw) {
  double lo = 1, hi = -1;
  int s = a2 < 0 ? a1 + a2 : a1, e = a2 < 0 ? a1 : a1 + a2;
  for (int a = s;; a = (int)floor(a / 5760.0 + 1) * 5760) {   /* the ends and the axes between */
    if (a > e)
      a = e;
    double t = a / 64.0 * PI / 180.0, v = h ? -sin(t) : cos(t);
    lo = fmin(lo, v);
    hi = fmax(hi, v);
    if (a == e)
      break;
  }
  double half = (h ? h : w) / 2.0, mid = (h ? y : x) + half;
  int from = (int)ceil(mid + lo * half - 1e-6), to = (int)floor(mid + hi * half + 1e-6);
  if (lw && to > from)
    to--;   /* a strip ends before its last pixel, as wide lines do */
  if (!w && !h)
    from = to = y;
  int c0 = (h ? x : y) - lw / 2, c1 = c0 + (lw ? lw : 1);
  for (int v = from; v <= to; v++) {
    if (h || !w)
      emit_mask(k, v, c0, c1);
    else
      for (int c = c0; c < c1; c++)
        emit_mask(k, c, v, v + 1);
  }
}

/* A thin (zero-width) arc: per quadrant, one pixel per column while the
 * curve is flatter than 45 degrees, then one pixel per row down to the
 * horizontal axis, mirrored about the centre. */
static void arc_thin(mask *k, int x, int y, int w, int h, int a1, int a2) {
  double cx = x + w / 2.0, cy = y + h / 2.0, rx = w / 2.0, ry = h / 2.0;
  if (w == 0 || h == 0) {
    arc_flat(k, x, y, w, h, a1, a2, 0);
    return;
  }
  double fx = (w & 1) ? 0.5 : 0, fy = (h & 1) ? 0.5 : 0;
  int cap = w + h + 8, n = 0;
  double *qx = malloc(sizeof(double) * (size_t)cap * 2);
  if (!qx)
    return;
  double *qy = qx + cap;
  double last = -1;
  for (double dx = fx; dx <= rx + 1e-9 && n < cap; dx += 1) {
    double t = 1 - dx * dx / (rx * rx);
    double yi = ry * sqrt(t > 0 ? t : 0);
    if (ry * ry * dx >= rx * rx * yi)
      break;
    qx[n] = dx;
    qy[n++] = last = grid_nearest(yi, fy);
  }
  double start = last >= 0 ? last : grid_nearest(ry, fy), least = fx;
  if (n == 1 && fx == 0 && rx >= 1) {   /* steep from the start: the top is three pixels wide */
    qx[n] = least = 1;
    qy[n++] = start;
  }
  for (double dy = start; dy >= fy - 1e-9 && n < cap; dy -= 1) {
    double t = 1 - dy * dy / (ry * ry);
    double xi = rx * sqrt(t > 0 ? t : 0);
    double gx = fmax(grid_nearest(xi, fx), least);
    int dup = 0;
    for (int i = 0; i < n; i++)
      if (qx[i] == gx && qy[i] == dy)
        dup = 1;
    if (!dup) {
      qx[n] = gx;
      qy[n++] = dy;
    }
    if (dy == 0.5)   /* a flat one reaches its full width in the last row */
      for (gx += 1; gx <= rx + 1e-9 && n < cap; gx += 1) {
        qx[n] = gx;
        qy[n++] = dy;
      }
  }
  /* The path runs from the top to the axis in every quadrant; [from, to] is
   * the part of it that is drawn. */
  int full = a2 >= 360 * 64 || a2 <= -360 * 64, lo = a2 < 0 ? a1 + a2 : a1, hi = a2 < 0 ? a1 : a1 + a2;
  for (int turn = -3; !full && turn <= 3; turn++)
    for (int m = 0; m < 4; m++) {
      /* the quadrant's angles, [q0, q0 + 90 degrees) */
      int q0 = (turn * 4 + m) * 5760, from = 0, to = n - 1;
      if (hi < q0 || lo >= q0 + 5760)
        continue;
      int up = !(m & 1);   /* the angle grows towards the top */
      if (lo > q0)
        thin_event(qx, qy, n, w, h, fx, fy, lo, up ? &to : &from);
      if (hi < q0 + 5760)
        thin_event(qx, qy, n, w, h, fx, fy, hi, up ? &from : &to);
      for (int i = from < 0 ? 0 : from; i <= to; i++)
        if (up ? qx[i] > 0 : qy[i] > 0)   /* a pixel on an axis belongs to the quadrant after it */
          thin_put(k, cx, cy, qx[i], qy[i], m);
    }
  for (int i = 0; full && i < n; i++)
    for (int m = 0; m < 4; m++)
      thin_put(k, cx, cy, qx[i], qy[i], m);
  free(qx);
}

/* The parameter of the point of the ellipse nearest to (px, py), both >= 0,
 * and the distance to it. */
static double ellipse_near(double px, double py, double rx, double ry, double *dist) {
  double lo = 0, hi = PI / 2, t = atan2(py * rx, px * ry);
  for (int i = 0; i < 40; i++) {
    double c = cos(t), n = sin(t);
    double ex = px - rx * c, ey = py - ry * n;
    double f = -ex * rx * n + ey * ry * c;   /* along the tangent: 0 at the foot */
    if (f > 0)
      lo = t;
    else
      hi = t;
    double df = -rx * rx * n * n - ry * ry * c * c - ex * rx * c - ey * ry * n;
    double u = df < 0 ? t - f / df : -1;
    if (!(u > lo && u < hi))
      u = (lo + hi) / 2;
    if (fabs(u - t) < 1e-10) {
      t = u;
      break;
    }
    t = u;
  }
  *dist = hypot(px - rx * cos(t), py - ry * sin(t));
  return t;
}

/* A wide arc is everything within half a line width of the ellipse, along its
 * normals. */
static void arc_outline(mask *k, int x, int y, int w, int h, int a1, int a2, int lw) {
  double cx = x + w / 2.0, cy = y + h / 2.0, rx = w / 2.0, ry = h / 2.0;
  if (lw < 1) {
    arc_thin(k, x, y, w, h, a1, a2);
    return;
  }
  if (w == 0 || h == 0) {
    arc_flat(k, x, y, w, h, a1, a2, lw);
    return;
  }
  double hw = lw / 2.0, rmin = fmin(rx, ry);
  int full = a2 >= 360 * 64 || a2 <= -360 * 64;
  for (int yy = (int)floor(cy - ry - hw) - 1; yy <= (int)ceil(cy + ry + hw) + 1; yy++) {
    double py = yy - cy;
    for (int xx = (int)floor(cx - rx - hw) - 1; xx <= (int)ceil(cx + rx + hw) + 1; xx++) {
      double px = xx - cx, dist;
      if (rmin > 0) {
        double f = sqrt(px * px / (rx * rx) + py * py / (ry * ry));
        if (fabs(f - 1) * rmin > hw + 1e-6)
          continue;
      }
      double t = ellipse_near(fabs(px), fabs(py), rx, ry, &dist);
      if (dist > hw + 1e-9)
        continue;
      if (dist > hw - 1e-9) {   /* on the edge: left and top edges belong to the arc */
        int out = px * px / (rx * rx) + py * py / (ry * ry) > 1;
        int before = fabs(px) > 1e-9 ? px < 0 : py < 0;
        if (out != before)
          continue;
      }
      if (full || in_angle(rx * cos(t) * (px < 0 ? -1 : 1), ry * sin(t) * (py < 0 ? -1 : 1), rx, ry, a1, a2))
        emit_mask(k, yy, xx, xx + 1);
    }
  }
}

static int arcs_common(bx_req *r, uint32_t *bad, int fill) {
  if (r->len < 12 || (r->len - 12) % 12)
    return BX_BadLength;
  target t;
  int err = draw_begin(r, &t, bad, 12);
  if (err)
    return err;
  for (size_t o = 12; o + 12 <= r->len; o += 12) {
    int x = (int16_t)R16(r, o), y = (int16_t)R16(r, o + 2), w = R16(r, o + 4), h = R16(r, o + 6);
    int a1 = (int16_t)R16(r, o + 8), a2 = (int16_t)R16(r, o + 10);
    int pad = t.gc->line_width + 2;
    mask k;
    if (mask_init(&k, x - pad, y - pad, x + w + pad + 1, y + h + pad + 1) < 0 || !k.m)
      continue;
    if (fill)
      arc_fill(&k, x, y, w, h, a1, a2, t.gc->arc_mode);
    else
      arc_outline(&k, x, y, w, h, a1, a2, t.gc->line_width);
    mask_draw(&t, &k);
  }
  target_done(&t);
  return 0;
}

int __bx_PolyArc(bx_req *r, uint32_t *bad) { return arcs_common(r, bad, 0); }
int __bx_PolyFillArc(bx_req *r, uint32_t *bad) { return arcs_common(r, bad, 1); }

/* ---- copies ---- */

/* the readable part of a source drawable, in its coordinates */
static int source_region(bx_drawable *d, bx_gc *g, bx_region *out, uint32_t **px, int *stride) {
  __bx_region_init(out);
  if (!d->is_window) {
    bx_pixmap *p = (bx_pixmap *)d;
    bx_rect r = {0, 0, d->width, d->height};
    __bx_region_add(out, &r);
    *px = p->px;
    *stride = d->width;
    return 0;
  }
  bx_window *w = (bx_window *)d;
  if (w->cls == 2)
    return BX_BadMatch;
  bx_window *top = __bx_toplevel(w);
  if (!top || !top->host || !top->host->px) {
    *px = NULL;
    *stride = 0;
    return 0;
  }
  int hx, hy;
  __bx_host_offset(w, &hx, &hy);
  *stride = top->host->pw;
  *px = top->host->px + (ptrdiff_t)hy * top->host->pw + hx;
  if (__bx_visible_region(w, g->subwindow_mode == 1, out) < 0)
    return BX_BadAlloc;
  bx_rect hb = {-hx, -hy, top->host->pw - hx, top->host->ph - hy};
  __bx_region_intersect(out, &hb);
  return 0;
}

static void graphics_expose(bx_client *c, uint32_t did, const bx_region *g, int major) {
  unsigned char ev[32];
  if (!g->n) {
    memset(ev, 0, sizeof ev);
    ev[0] = BX_NoExpose;
    bx_put32le(ev + 4, did);
    ev[10] = (unsigned char)major;
    __bx_event(c, ev);
    return;
  }
  for (int i = 0; i < g->n; i++) {
    memset(ev, 0, sizeof ev);
    ev[0] = BX_GraphicsExpose;
    bx_put32le(ev + 4, did);
    int x = g->r[i].x1, y = g->r[i].y1, w = g->r[i].x2 - x, h = g->r[i].y2 - y, cnt = g->n - 1 - i;
    ev[8] = (unsigned char)x;
    ev[9] = (unsigned char)(x >> 8);
    ev[10] = (unsigned char)y;
    ev[11] = (unsigned char)(y >> 8);
    ev[12] = (unsigned char)w;
    ev[13] = (unsigned char)(w >> 8);
    ev[14] = (unsigned char)h;
    ev[15] = (unsigned char)(h >> 8);
    ev[18] = (unsigned char)cnt;
    ev[19] = (unsigned char)(cnt >> 8);
    ev[20] = (unsigned char)major;
    __bx_event(c, ev);
  }
}

static int copy_common(bx_req *r, uint32_t *bad, int plane) {
  size_t need = plane ? 32 : 28;
  if (r->len != need)
    return BX_BadLength;
  uint32_t sid = R32(r, 4), did = R32(r, 8), gid = R32(r, 12);
  int sx = (int16_t)R16(r, 16), sy = (int16_t)R16(r, 18), dx = (int16_t)R16(r, 20), dy = (int16_t)R16(r, 22);
  int w = R16(r, 24), h = R16(r, 26);
  uint32_t bitplane = plane ? R32(r, 28) : 0;
  int err = 0;
  bx_drawable *s = __bx_drawable_get(r, sid, &err);
  if (!s) {
    *bad = sid;
    return err;
  }
  bx_drawable *d = __bx_drawable_get(r, did, &err);
  if (!d) {
    *bad = did;
    return err;
  }
  bx_gc *g = __bx_lookup(gid, BX_RES_GC);
  if (!g) {
    *bad = gid;
    return BX_BadGC;
  }
  if (g->depth != (d->depth ? d->depth : 24))
    return BX_BadMatch;
  if (!plane && s->depth != d->depth)
    return BX_BadMatch;
  if (plane && (bitplane == 0 || (bitplane & (bitplane - 1)) || bitplane > depth_mask(s->depth))) {
    *bad = bitplane;
    return BX_BadValue;
  }
  target t;
  err = target_init(&t, d, g);
  if (err)
    return err;
  bx_region src;
  uint32_t *spx;
  int sstride;
  err = source_region(s, g, &src, &spx, &sstride);
  if (err) {
    target_done(&t);
    return err;
  }
  /* snapshot the source rectangle (the areas may overlap) */
  uint32_t *tmp = NULL;
  uint8_t *ok = NULL;
  if (w > 0 && h > 0) {
    tmp = malloc((size_t)w * (size_t)h * sizeof *tmp);
    ok = calloc((size_t)w * (size_t)h, 1);
  }
  bx_region miss;
  __bx_region_init(&miss);
  if (w > 0 && h > 0 && (!tmp || !ok)) {
    free(tmp);
    free(ok);
    __bx_region_free(&src);
    target_done(&t);
    return BX_BadAlloc;
  }
  if (w > 0 && h > 0) {
    bx_rect want = {sx, sy, sx + w, sy + h};
    bx_region have = src;
    src.r = NULL;
    __bx_region_intersect(&have, &want);
    for (int i = 0; spx && i < have.n; i++)
      for (int y = have.r[i].y1; y < have.r[i].y2; y++)
        for (int x = have.r[i].x1; x < have.r[i].x2; x++) {
          size_t k = (size_t)(y - sy) * w + (x - sx);
          tmp[k] = spx[(ptrdiff_t)y * sstride + x];
          ok[k] = 1;
        }
    /* the missing parts, in destination coordinates */
    __bx_region_add(&miss, &(bx_rect){dx, dy, dx + w, dy + h});
    for (int i = 0; i < have.n; i++) {
      bx_rect hr = {have.r[i].x1 - sx + dx, have.r[i].y1 - sy + dy, have.r[i].x2 - sx + dx, have.r[i].y2 - sy + dy};
      __bx_region_subtract(&miss, &hr);
    }
    __bx_region_canon(&miss);
    __bx_region_free(&have);
    /* write */
    for (int i = 0; t.px && i < t.clip.n; i++) {
      const bx_rect *c = &t.clip.r[i];
      int x1 = dx > c->x1 ? dx : c->x1, x2 = dx + w < c->x2 ? dx + w : c->x2;
      int y1 = dy > c->y1 ? dy : c->y1, y2 = dy + h < c->y2 ? dy + h : c->y2;
      if (x1 >= x2 || y1 >= y2)
        continue;
      bbox(&t, x1, y1, x2, y2);
      for (int y = y1; y < y2; y++) {
        uint32_t *row = t.px + (ptrdiff_t)y * t.stride;
        const uint32_t *sr = tmp + (size_t)(y - dy) * w;
        const uint8_t *okr = ok + (size_t)(y - dy) * w;
        for (int x = x1; x < x2; x++) {
          if (!okr[x - dx])
            continue;
          uint32_t v = sr[x - dx];
          if (plane)
            v = (v & bitplane) ? g->fg : g->bg;
          put_px(&t, &row[x], v);
        }
      }
    }
    /* uncovered destination areas get the window background */
    if (d->is_window && miss.n) {
      bx_region vis;
      if (__bx_visible_region((bx_window *)d, 0, &vis) == 0) {
        bx_region m2 = miss;
        m2.r = malloc(sizeof(bx_rect) * (size_t)(miss.n ? miss.n : 1));
        if (m2.r) {
          memcpy(m2.r, miss.r, sizeof(bx_rect) * (size_t)miss.n);
          m2.cap = miss.n;
          __bx_region_intersect_region(&m2, &vis);
          for (int i = 0; i < m2.n; i++)
            __bx_paint_background((bx_window *)d, &m2.r[i]);
          free(m2.r);
        }
        __bx_region_free(&vis);
      }
    }
  }
  free(tmp);
  free(ok);
  if (g->graphics_exposures)
    graphics_expose(r->c, did, &miss, plane ? 63 : 62);
  __bx_region_free(&miss);
  __bx_region_free(&src);
  target_done(&t);
  return 0;
}

int __bx_CopyArea(bx_req *r, uint32_t *bad) { return copy_common(r, bad, 0); }
int __bx_CopyPlane(bx_req *r, uint32_t *bad) { return copy_common(r, bad, 1); }

/* ---- images ---- */

int __bx_image_bpp(int depth) { return depth == 1 ? 1 : depth <= 8 ? 8 : 32; }

/* bytes of one scanline of a w-pixel image (scanline pad 32) */
size_t __bx_image_stride(int format, int depth, int w) {
  return ((size_t)w * (size_t)(format == 2 ? __bx_image_bpp(depth) : 1) + 31) / 32 * 4;
}

/* Draws the w x h part at (sx,sy) of an image of `rows` scanlines (per plane
 * for XY formats) at (dx,dy) with the target's GC. The caller has checked
 * that the data is all there. */
void __bx_put_image(bx_target *tp, int format, int depth, const unsigned char *data, size_t stride, int rows, int sx,
                    int sy, int w, int h, int dx, int dy) {
  target t = *tp;
  const bx_gc *g = t.gc;
  uint32_t pm = g->plane_mask & t.dmask;
  int fast = g->function == 3 && pm == t.dmask;
  int bpp = __bx_image_bpp(depth);
  for (int i = 0; t.px && i < t.clip.n; i++) {
    const bx_rect *c = &t.clip.r[i];
    int x1 = dx > c->x1 ? dx : c->x1, x2 = dx + w < c->x2 ? dx + w : c->x2;
    int y1 = dy > c->y1 ? dy : c->y1, y2 = dy + h < c->y2 ? dy + h : c->y2;
    if (x1 >= x2 || y1 >= y2)
      continue;
    bbox(&t, x1, y1, x2, y2);
    for (int y = y1; y < y2; y++) {
      uint32_t *row = t.px + (ptrdiff_t)y * t.stride;
      const unsigned char *line = data + (size_t)(y - dy + sy) * stride;
      int ix = x1 - dx + sx;   /* image column of x1 */
      if (format == 2 && bpp == 32) {
        const unsigned char *src = line + (size_t)ix * 4;
        if (fast && t.dmask == 0xffffffffu) {
          memcpy(row + x1, src, (size_t)(x2 - x1) * 4);
        } else if (fast) {
          uint32_t m = t.dmask;
          for (int x = x1; x < x2; x++, src += 4)
            row[x] = bx_le32(src) & m;
        } else {
          for (int x = x1; x < x2; x++, src += 4)
            put_px(&t, &row[x], bx_le32(src));
        }
      } else if (format == 2 && bpp == 8) {
        const unsigned char *src = line + ix;
        for (int x = x1; x < x2; x++)
          put_px(&t, &row[x], *src++);
      } else if (format == 2 || format == 0) {
        /* one bit per pixel, LSB first within each 32-bit unit (byte order LSB) */
        for (int x = x1; x < x2; x++, ix++) {
          int v = (line[ix >> 3] >> (ix & 7)) & 1;
          put_px(&t, &row[x], format == 0 ? (v ? g->fg : g->bg) : (uint32_t)v);
        }
      } else {
        /* XYPixmap: depth planes, most significant first */
        for (int x = x1; x < x2; x++, ix++) {
          uint32_t v = 0;
          for (int p = 0; p < depth; p++) {
            const unsigned char *src = line + (size_t)p * (size_t)rows * stride;
            v |= (uint32_t)((src[ix >> 3] >> (ix & 7)) & 1) << (depth - 1 - p);
          }
          put_px(&t, &row[x], v);
        }
      }
    }
  }
  *tp = t;
}

/* BadMatch unless an image of this format and depth can go to d */
int __bx_image_match(const bx_drawable *d, int format, int depth, int left) {
  if (format == 2 ? depth != d->depth || left != 0 : format == 0 ? depth != 1 : depth != d->depth)
    return BX_BadMatch;
  return left >= 32 ? BX_BadMatch : 0;
}

int __bx_PutImage(bx_req *r, uint32_t *bad) {
  if (r->len < 24)
    return BX_BadLength;
  int format = R8(r, 1);
  int w = R16(r, 12), h = R16(r, 14);
  int dx = (int16_t)R16(r, 16), dy = (int16_t)R16(r, 18);
  int left = R8(r, 20), depth = R8(r, 21);
  if (format > 2) {
    *bad = (uint32_t)format;
    return BX_BadValue;
  }
  target t;
  int err = draw_begin(r, &t, bad, 24);
  if (err)
    return err;
  err = __bx_image_match(t.d, format, depth, left);
  if (!err) {
    size_t stride = __bx_image_stride(format, depth, w + left);
    size_t need = stride * (size_t)h * (size_t)(format == 1 ? depth : 1);
    if (r->len != 24 + need)
      err = BX_BadLength;
    else
      __bx_put_image(&t, format, depth, r->p + 24, stride, h, left, 0, w, h, dx, dy);
  }
  target_done(&t);
  return err;
}

/* The checks of GetImage: 0 or an error. *visual gets the window's visual, 0
 * for a pixmap; *size the bytes of the image. */
int __bx_get_image_check(bx_req *r, uint32_t did, int format, int x, int y, int w, int h, uint32_t pm, bx_drawable **dp,
                         uint32_t *visual, size_t *size, uint32_t *bad) {
  if (format != 1 && format != 2) {
    *bad = (uint32_t)format;
    return BX_BadValue;
  }
  int err = 0;
  bx_drawable *d = __bx_drawable_get(r, did, &err);
  if (!d) {
    *bad = did;
    return err;
  }
  *visual = 0;
  if (d->is_window) {
    bx_window *win = (bx_window *)d;
    if (!__bx_viewable(win) || win->cls == 2)
      return BX_BadMatch;
    if (x < -win->bw || y < -win->bw || x + w > win->d.width + win->bw || y + h > win->d.height + win->bw)
      return BX_BadMatch;
    *visual = win->visual;
  } else if (x < 0 || y < 0 || x + w > d->width || y + h > d->height) {
    return BX_BadMatch;
  }
  *dp = d;
  *size = __bx_image_stride(format, d->depth, w) * (size_t)h;
  if (format == 1)
    *size *= (size_t)popc(pm & depth_mask(d->depth));
  return 0;
}

/* Stores the image (every byte of it) at o; the arguments have passed
 * __bx_get_image_check. */
void __bx_get_image(bx_drawable *d, int format, int x, int y, int w, int h, uint32_t pm, unsigned char *o) {
  uint32_t *px = NULL;
  int stride = 0;
  /* the part of a window outside its surface reads as 0 */
  int lx = x, ly = y, hx = x + w, hy = y + h;
  if (d->is_window) {
    bx_window *top = __bx_toplevel((bx_window *)d);
    if (top && top->host && top->host->px) {
      int ox, oy;
      __bx_host_offset((bx_window *)d, &ox, &oy);
      stride = top->host->pw;
      px = top->host->px + (ptrdiff_t)oy * stride + ox;
      if (lx < -ox)
        lx = -ox;
      if (ly < -oy)
        ly = -oy;
      if (hx > top->host->pw - ox)
        hx = top->host->pw - ox;
      if (hy > top->host->ph - oy)
        hy = top->host->ph - oy;
    }
  } else {
    px = ((bx_pixmap *)d)->px;
    stride = d->width;
  }
  int depth = d->depth, bpp = __bx_image_bpp(depth);
  uint32_t dm = depth_mask(depth) & pm;
  size_t rs = __bx_image_stride(format, depth, w);
  if (!px || bpp != 32 || format != 2 || lx != x || ly != y || hx != x + w || hy != y + h)
    memset(o, 0, rs * (size_t)h * (size_t)(format == 1 ? popc(dm) : 1));
  if (!px)
    return;
  if (format == 2) {
    for (int yy = ly; yy < hy; yy++) {
      const uint32_t *s = px + (ptrdiff_t)yy * stride;
      unsigned char *q = o + (size_t)(yy - y) * rs;
      if (bpp == 32)
        for (int xx = lx; xx < hx; xx++)
          bx_put32le(q + 4 * (xx - x), s[xx] & dm);
      else if (bpp == 8)
        for (int xx = lx; xx < hx; xx++)
          q[xx - x] = (unsigned char)(s[xx] & dm);
      else
        for (int xx = lx; xx < hx; xx++)
          if (s[xx] & dm)
            q[(xx - x) >> 3] |= (unsigned char)(1u << ((xx - x) & 7));
    }
    return;
  }
  /* XYPixmap: the planes in pm, most significant first */
  for (int b = depth - 1; b >= 0; b--) {
    if (!(dm & (1u << b)))
      continue;
    for (int yy = ly; yy < hy; yy++)
      for (int xx = lx; xx < hx; xx++)
        if (px[(ptrdiff_t)yy * stride + xx] >> b & 1)
          o[(size_t)(yy - y) * rs + ((xx - x) >> 3)] |= (unsigned char)(1u << ((xx - x) & 7));
    o += rs * (size_t)h;
  }
}

int __bx_GetImage(bx_req *r, uint32_t *bad) {
  if (r->len != 20)
    return BX_BadLength;
  int format = R8(r, 1);
  int x = (int16_t)R16(r, 8), y = (int16_t)R16(r, 10), w = R16(r, 12), h = R16(r, 14);
  uint32_t pm = R32(r, 16), visual;
  bx_drawable *d;
  size_t size;
  int err = __bx_get_image_check(r, R32(r, 4), format, x, y, w, h, pm, &d, &visual, &size, bad);
  if (err)
    return err;
  unsigned char *p = __bx_reply(r->c, size);
  if (!p)
    return 0;
  p[1] = d->depth;
  bx_wr32(r->c, p + 8, visual);
  __bx_get_image(d, format, x, y, w, h, pm, p + 32);
  return 0;
}

/* ---- for the extensions ---- */

int __bx_target_init(bx_target *t, bx_drawable *d, bx_gc *gc) { return target_init(t, d, gc); }
void __bx_target_done(bx_target *t) { target_done(t); }
void __bx_target_bbox(bx_target *t, int x1, int y1, int x2, int y2) { bbox(t, x1, y1, x2, y2); }
void __bx_bitmap_region(bx_pixmap *m, int ox, int oy, bx_region *g) { bitmap_region(m, ox, oy, g); }
int __bx_draw_begin(bx_req *r, bx_target *t, uint32_t did, uint32_t gid, uint32_t *bad) {
  int err = 0;
  bx_drawable *d = __bx_drawable_get(r, did, &err);
  if (!d) {
    *bad = did;
    return err;
  }
  bx_gc *g = __bx_lookup(gid, BX_RES_GC);
  if (!g) {
    *bad = gid;
    return BX_BadGC;
  }
  if (g->depth != (d->depth ? d->depth : 24))
    return BX_BadMatch;
  return target_init(t, d, g);
}

/* ---- text ---- */

static void draw_glyph(target *t, const bx_glyph *g, int x, int y) {
  int w = g->rsb - g->lsb, h = g->ascent + g->descent;
  x += g->lsb;
  y -= g->ascent;
  for (int gy = 0; gy < h; gy++) {
    const uint8_t *row = g->bits + (size_t)gy * g->stride;
    int gx = 0;
    while (gx < w) {
      while (gx < w && !(row[gx >> 3] >> (7 - (gx & 7)) & 1))
        gx++;
      int s = gx;
      while (gx < w && (row[gx >> 3] >> (7 - (gx & 7)) & 1))
        gx++;
      if (gx > s)
        span(t, y + gy, x + s, x + gx, 0);
    }
  }
}

/* n characters (1 or 2 bytes each, 2-byte ones big-endian) at (x,y);
 * returns the x after them. Nothing is drawn with t NULL. */
static int draw_chars(target *t, bx_font *f, const unsigned char *s, int n, int two, int x, int y) {
  for (int i = 0; i < n; i++) {
    const bx_glyph *g = __bx_font_glyph(f, two ? (unsigned)s[2 * i] << 8 | s[2 * i + 1] : s[i]);
    if (!g)
      continue;
    if (t && g->bits)
      draw_glyph(t, g, x, y);
    x += g->width;
  }
  return x;
}

int __bx_PolyText(bx_req *r, uint32_t *bad) {
  target t;
  int err = draw_begin(r, &t, bad, 16);
  if (err)
    return err;
  int two = r->op == 75, y = (int16_t)R16(r, 14);
  int x = (int16_t)R16(r, 12);
  bx_font *f = t.gc->font ? t.gc->font : __bx_font_default();
  /* the items: a length, a delta, the characters; or 255 and a font id in
   * big-endian order, which also changes the GC's font */
  size_t o = 16;
  while (o + 2 <= r->len) {
    int n = r->p[o];
    if (n == 255) {
      if (o + 5 > r->len)
        break;
      uint32_t id = (uint32_t)r->p[o + 1] << 24 | (uint32_t)r->p[o + 2] << 16 | (uint32_t)r->p[o + 3] << 8 | r->p[o + 4];
      bx_font *nf = __bx_lookup(id, BX_RES_FONT);
      if (!nf) {
        *bad = id;
        err = BX_BadFont;
        break;
      }
      nf->refs++;
      __bx_font_unref(t.gc->font);
      t.gc->font = f = nf;
      o += 5;
      continue;
    }
    size_t bytes = (size_t)n << two;
    if (o + 2 + bytes > r->len) {
      if (n && o + 4 < r->len)
        err = BX_BadLength;
      break;   /* else: padding */
    }
    x += (int8_t)r->p[o + 1];
    x = draw_chars(&t, f, r->p + o + 2, n, two, x, y);
    o += 2 + bytes;
  }
  target_done(&t);
  return err;
}

int __bx_ImageText(bx_req *r, uint32_t *bad) {
  target t;
  int err = draw_begin(r, &t, bad, 16);
  if (err)
    return err;
  int n = R8(r, 1), two = r->op == 77;
  if (r->len != ((16 + ((size_t)n << two) + 3) & ~(size_t)3)) {
    target_done(&t);
    return BX_BadLength;
  }
  int x = (int16_t)R16(r, 12), y = (int16_t)R16(r, 14), asc, desc;
  bx_font *f = t.gc->font ? t.gc->font : __bx_font_default();
  __bx_font_extents(f, &asc, &desc);
  /* the background box, then the characters, with GXcopy and solid fill */
  bx_gc *g = t.gc, g2 = *g;
  g2.function = 3;
  g2.fill_style = 0;
  g2.fg = g->bg;
  t.gc = &g2;
  int x2 = draw_chars(NULL, f, r->p + 16, n, two, x, y);
  if (x2 >= x)
    fill_rect(&t, x, y - asc, x2 - x, asc + desc);
  else
    fill_rect(&t, x2, y - asc, x - x2, asc + desc);
  g2.fg = g->fg;
  draw_chars(&t, f, r->p + 16, n, two, x, y);
  t.gc = g;
  target_done(&t);
  return 0;
}
