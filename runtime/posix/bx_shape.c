/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_shape.c - BX: the SHAPE extension 1.1.
 *
 * A window's shapes are regions in its own (interior) coordinates; the
 * window tree asks for them when it computes what is visible and which
 * window is under the pointer (bx_window.c). A top-level's bounding shape is
 * also the region of its HWND: a shaped top-level shows no frame, its window
 * is exactly the shape. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

#define SHAPE_EVENT 69

/* the shape a window without one has */
static bx_rect default_rect(const bx_window *w, int kind) {
  int b = kind == BX_SHAPE_CLIP ? 0 : w->bw;
  return (bx_rect){-b, -b, w->d.width + b, w->d.height + b};
}

int __bx_shape_get(const bx_window *w, int kind, bx_region *out) {
  __bx_region_init(out);
  if (w->shape && w->shape->set[kind]) {
    const bx_region *g = &w->shape->g[kind];
    for (int i = 0; i < g->n; i++)
      if (__bx_region_add(out, &g->r[i]) < 0)
        return -1;
    return 0;
  }
  bx_rect r = default_rect(w, kind);
  return __bx_region_add(out, &r);
}

int __bx_shape_contains(const bx_window *w, int kind, int x, int y) {
  if (!w->shape || !w->shape->set[kind])
    return 1;
  const bx_region *g = &w->shape->g[kind];
  for (int i = 0; i < g->n; i++)
    if (x >= g->r[i].x1 && x < g->r[i].x2 && y >= g->r[i].y1 && y < g->r[i].y2)
      return 1;
  return 0;
}

static bx_rect extents(const bx_region *g) {
  if (!g->n)
    return (bx_rect){0, 0, 0, 0};
  bx_rect b = g->r[0];
  for (int i = 1; i < g->n; i++) {
    const bx_rect *r = &g->r[i];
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

bx_rect __bx_region_extents(const bx_region *g) { return extents(g); }

static void notify(bx_window *w, int kind) {
  bx_region g;
  if (!w->shape || !w->shape->sel || __bx_shape_get(w, kind, &g) < 0)
    return;
  bx_rect b = extents(&g);
  __bx_region_free(&g);
  uint32_t t = __bx_time();
  unsigned char ev[32] = {SHAPE_EVENT, (unsigned char)kind};
  bx_put32le(ev + 4, w->d.r.id);
  bx_put32le(ev + 8, (uint32_t)(b.x1 & 0xffff) | (uint32_t)(b.y1 & 0xffff) << 16);
  bx_put32le(ev + 12, (uint32_t)(b.x2 - b.x1) & 0xffff | (uint32_t)(b.y2 - b.y1) << 16);
  bx_put32le(ev + 16, t);
  ev[20] = w->shape->set[kind];
  for (bx_evsel *s = w->shape->sel; s; s = s->next)
    __bx_event(s->c, ev);
}

static bx_shape *shape_of(bx_window *w) {
  if (!w->shape)
    w->shape = calloc(1, sizeof *w->shape);
  return w->shape;
}

/* takes over g; NULL removes the shape */
int __bx_shape_set(bx_window *w, int kind, bx_region *g) {
  if (!g && !(w->shape && w->shape->set[kind]))
    return 0;
  bx_shape *s = shape_of(w);
  if (!s) {
    __bx_region_free(g);
    return BX_BadAlloc;
  }
  void *sn = kind == BX_SHAPE_INPUT ? NULL : __bx_tree_change_begin(w);
  __bx_region_free(&s->g[kind]);
  s->set[kind] = g != NULL;
  if (g) {
    __bx_region_canon(g);
    s->g[kind] = *g;
    __bx_region_init(g);
  }
  __bx_tree_change_end(sn);
  if (kind == BX_SHAPE_BOUNDING)
    __bx_host_shape(w);
  notify(w, kind);
  return 0;
}

enum { OpSet, OpUnion, OpIntersect, OpSubtract, OpInvert };

/* applies src (taken over; NULL: None) to the shape */
static int operate(bx_window *w, int kind, int op, bx_region *src, int dx, int dy) {
  int set = w->shape && w->shape->set[kind];
  if (src)
    __bx_region_translate(src, dx, dy);
  if (op == OpSet)
    return __bx_shape_set(w, kind, src);
  if (!src)
    return 0;
  bx_region d;
  __bx_region_init(&d);
  switch (op) {
  case OpUnion:
    if (!set) {   /* already everything */
      __bx_region_free(src);
      return 0;
    }
    for (int i = 0; i < w->shape->g[kind].n; i++)
      __bx_region_add(src, &w->shape->g[kind].r[i]);
    break;
  case OpIntersect:
    if (set)
      __bx_region_intersect_region(src, &w->shape->g[kind]);
    break;
  case OpSubtract:
    if (__bx_shape_get(w, kind, &d) < 0) {
      __bx_region_free(src);
      return BX_BadAlloc;
    }
    for (int i = 0; i < src->n; i++)
      __bx_region_subtract(&d, &src->r[i]);
    __bx_region_free(src);
    *src = d;
    break;
  case OpInvert:   /* source minus destination; an unshaped destination covers everything */
    if (!set)
      src->n = 0;
    else
      for (int i = 0; i < w->shape->g[kind].n; i++)
        __bx_region_subtract(src, &w->shape->g[kind].r[i]);
    break;
  }
  return __bx_shape_set(w, kind, src);
}

static void window_gone(bx_window *w) {
  bx_shape *s = w->shape;
  if (!s)
    return;
  w->shape = NULL;
  for (int k = 0; k < 3; k++)
    __bx_region_free(&s->g[k]);
  while (s->sel) {
    bx_evsel *n = s->sel->next;
    free(s->sel);
    s->sel = n;
  }
  free(s);
}

static void drop_client(bx_window *w, bx_client *c) {
  if (w->shape)
    for (bx_evsel **p = &w->shape->sel; *p;)
      if ((*p)->c == c) {
        bx_evsel *d = *p;
        *p = d->next;
        free(d);
      } else {
        p = &(*p)->next;
      }
  for (bx_window *k = w->first; k; k = k->next)
    drop_client(k, c);
}

static void client_gone(bx_client *c) {
  if (__bx.root)
    drop_client(__bx.root, c);
}

static int check(bx_req *r, uint32_t wid, int op, int kind, int kind2, bx_window **w, uint32_t *bad) {
  *w = __bx_window_get(r, wid);
  if (!*w) {
    *bad = wid;
    return BX_BadWindow;
  }
  int v = op > 4 ? op : kind > 2 ? kind : kind2 > 2 ? kind2 : -1;
  if (v >= 0) {
    *bad = (uint32_t)v;
    return BX_BadValue;
  }
  return 0;
}

static int rectangles(bx_req *r, uint32_t *bad) {
  if (r->len < 16 || (r->len - 16) % 8)
    return BX_BadLength;
  bx_window *w;
  int err = check(r, R32(r, 8), R8(r, 4), R8(r, 5), 0, &w, bad);
  if (err)
    return err;
  if (R8(r, 6) > 3) {
    *bad = R8(r, 6);
    return BX_BadValue;
  }
  bx_region g;
  __bx_region_init(&g);
  for (size_t o = 16; o < r->len; o += 8) {
    int x = (int16_t)R16(r, o), y = (int16_t)R16(r, o + 2);
    bx_rect q = {x, y, x + R16(r, o + 4), y + R16(r, o + 6)};
    if (__bx_region_add(&g, &q) < 0) {
      __bx_region_free(&g);
      return BX_BadAlloc;
    }
  }
  return operate(w, R8(r, 5), R8(r, 4), &g, (int16_t)R16(r, 12), (int16_t)R16(r, 14));
}

static int mask(bx_req *r, uint32_t *bad) {
  if (r->len != 20)
    return BX_BadLength;
  bx_window *w;
  int err = check(r, R32(r, 8), R8(r, 4), R8(r, 5), 0, &w, bad);
  if (err)
    return err;
  uint32_t pid = R32(r, 16);
  if (!pid)
    return operate(w, R8(r, 5), R8(r, 4), NULL, 0, 0);
  bx_pixmap *p = __bx_lookup(pid, BX_RES_PIXMAP);
  if (!p) {
    *bad = pid;
    return BX_BadPixmap;
  }
  if (p->d.depth != 1)
    return BX_BadMatch;
  bx_region g;
  __bx_bitmap_region(p, 0, 0, &g);
  return operate(w, R8(r, 5), R8(r, 4), &g, (int16_t)R16(r, 12), (int16_t)R16(r, 14));
}

static int combine(bx_req *r, uint32_t *bad) {
  if (r->len != 20)
    return BX_BadLength;
  bx_window *w;
  int err = check(r, R32(r, 8), R8(r, 4), R8(r, 5), R8(r, 6), &w, bad);
  if (err)
    return err;
  bx_window *s = __bx_window_get(r, R32(r, 16));
  if (!s) {
    *bad = R32(r, 16);
    return BX_BadWindow;
  }
  bx_region g;
  if (__bx_shape_get(s, R8(r, 6), &g) < 0)
    return BX_BadAlloc;
  return operate(w, R8(r, 5), R8(r, 4), &g, (int16_t)R16(r, 12), (int16_t)R16(r, 14));
}

static int offset(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  bx_window *w;
  int kind = R8(r, 4), err = check(r, R32(r, 8), 0, kind, 0, &w, bad);
  if (err)
    return err;
  if (!w->shape || !w->shape->set[kind])
    return 0;
  bx_region g;
  if (__bx_shape_get(w, kind, &g) < 0)
    return BX_BadAlloc;
  return operate(w, kind, OpSet, &g, (int16_t)R16(r, 12), (int16_t)R16(r, 14));
}

static void put_rect(bx_client *c, unsigned char *p, const bx_rect *b) {
  bx_wr16(c, p, (uint32_t)b->x1);
  bx_wr16(c, p + 2, (uint32_t)b->y1);
  bx_wr16(c, p + 4, (uint32_t)(b->x2 - b->x1));
  bx_wr16(c, p + 6, (uint32_t)(b->y2 - b->y1));
}

static int select_input(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  bx_window *w = __bx_window_get(r, R32(r, 4));
  if (!w) {
    *bad = R32(r, 4);
    return BX_BadWindow;
  }
  int on = R8(r, 8);
  if (on > 1) {
    *bad = (uint32_t)on;
    return BX_BadValue;
  }
  bx_shape *s = shape_of(w);
  if (!s)
    return BX_BadAlloc;
  bx_evsel **p = &s->sel;
  while (*p && (*p)->c != r->c)
    p = &(*p)->next;
  if (on && !*p) {
    bx_evsel *e = calloc(1, sizeof *e);
    if (!e)
      return BX_BadAlloc;
    e->c = r->c;
    *p = e;
  } else if (!on && *p) {
    bx_evsel *e = *p;
    *p = e->next;
    free(e);
  }
  return 0;
}

static int dispatch(bx_req *r, uint32_t *bad) {
  bx_client *c = r->c;
  bx_window *w = NULL;
  switch (r->data) {
  case 0: {
    if (r->len != 4)
      return BX_BadLength;
    unsigned char *p = __bx_reply(c, 0);
    if (p) {
      bx_wr16(c, p + 8, 1);
      bx_wr16(c, p + 10, 1);
    }
    return 0;
  }
  case 1: return rectangles(r, bad);
  case 2: return mask(r, bad);
  case 3: return combine(r, bad);
  case 4: return offset(r, bad);
  case 6: return select_input(r, bad);
  }
  if (r->data != 5 && r->data != 7 && r->data != 8)
    return BX_BadRequest;
  if (r->len != (r->data == 8 ? 12 : 8))
    return BX_BadLength;
  w = __bx_window_get(r, R32(r, 4));
  if (!w) {
    *bad = R32(r, 4);
    return BX_BadWindow;
  }
  if (r->data == 5) {   /* QueryExtents */
    bx_rect e[2];
    for (int k = 0; k < 2; k++) {
      bx_region g;
      if (__bx_shape_get(w, k, &g) < 0)
        return BX_BadAlloc;
      e[k] = extents(&g);
      __bx_region_free(&g);
    }
    unsigned char *p = __bx_reply(c, 0);
    if (p) {
      p[8] = w->shape && w->shape->set[0];
      p[9] = w->shape && w->shape->set[1];
      put_rect(c, p + 12, &e[0]);
      put_rect(c, p + 20, &e[1]);
    }
    return 0;
  }
  if (r->data == 7) {   /* InputSelected */
    int on = 0;
    for (bx_evsel *s = w->shape ? w->shape->sel : NULL; s; s = s->next)
      on |= s->c == c;
    unsigned char *p = __bx_reply(c, 0);
    if (p)
      p[1] = (unsigned char)on;
    return 0;
  }
  int kind = R8(r, 8);
  if (kind > 2) {
    *bad = (uint32_t)kind;
    return BX_BadValue;
  }
  bx_region g;
  if (__bx_shape_get(w, kind, &g) < 0)
    return BX_BadAlloc;
  unsigned char *p = __bx_reply(c, (size_t)g.n * 8);
  if (p) {
    p[1] = 3;   /* YXBanded */
    bx_wr32(c, p + 8, (uint32_t)g.n);
    for (int i = 0; i < g.n; i++)
      put_rect(c, p + 32 + 8 * i, &g.r[i]);
  }
  __bx_region_free(&g);
  return 0;
}

static const char *const layouts[] = {"4222241"};

const bx_ext __bx_ext_shape = {.name = "SHAPE", .major = 135, .first_event = SHAPE_EVENT, .nevents = 1,
                               .dispatch = dispatch, .client_gone = client_gone, .window_gone = window_gone,
                               .ev_layout = layouts};
