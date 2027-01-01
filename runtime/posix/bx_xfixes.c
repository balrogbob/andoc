/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_xfixes.c - BX: the XFIXES extension 4.0: regions, selection and cursor
 * tracking, cursor images and names, hiding the cursor. */
#include <stdlib.h>
#include <string.h>
#include "bx_render.h"

#define XFIXES_EVENT 66      /* SelectionNotify, CursorNotify */
#define XFIXES_ERROR 134     /* BadRegion */

/* ---- regions ---- */

typedef struct regres {
  bx_xres x;
  bx_region g;
} regres;

bx_region *__bx_xfixes_region(uint32_t id, uint32_t *bad, int *err) {
  regres *p = __bx_lookup(id, BX_RES_REGION);
  if (!p) {
    *bad = id;
    *err = XFIXES_ERROR;
    return NULL;
  }
  return &p->g;
}

static void reg_destroy(bx_xres *x) {
  __bx_region_free(&((regres *)x)->g);
  free(x);
}

/* a new region with the contents of g (taken over) */
static int reg_new(bx_req *r, uint32_t id, bx_region *g) {
  regres *p = calloc(1, sizeof *p);
  if (p) {
    p->g = *g;
    __bx_region_canon(&p->g);
    if (__bx_xres_add(r->c, &p->x, id, BX_RES_REGION, reg_destroy) == 0)
      return 0;
    free(p);
  }
  __bx_region_free(g);
  return BX_BadAlloc;
}

static int read_rects(bx_req *r, size_t off, bx_region *g) {
  __bx_region_init(g);
  if (r->len < off || (r->len - off) % 8)
    return BX_BadLength;
  for (size_t o = off; o < r->len; o += 8) {
    int x = (int16_t)R16(r, o), y = (int16_t)R16(r, o + 2);
    bx_rect q = {x, y, x + R16(r, o + 4), y + R16(r, o + 6)};
    if (__bx_region_add(g, &q) < 0) {
      __bx_region_free(g);
      return BX_BadAlloc;
    }
  }
  return 0;
}

static int reg_copy(bx_region *d, const bx_region *s) {
  __bx_region_init(d);
  for (int i = 0; i < s->n; i++)
    if (__bx_region_add(d, &s->r[i]) < 0) {
      __bx_region_free(d);
      return BX_BadAlloc;
    }
  return 0;
}

static void reg_replace(bx_region *d, bx_region *g) {
  __bx_region_canon(g);
  __bx_region_free(d);
  *d = *g;
}

/* the client clip of a GC or a picture as a region; BadMatch without one */
static int gc_clip(const bx_gc *c, bx_region *g) {
  if (c->clip_mask) {
    __bx_bitmap_region(c->clip_mask, 0, 0, g);
    return 0;
  }
  if (c->nclip < 0)
    return BX_BadMatch;
  __bx_region_init(g);
  for (int i = 0; i < c->nclip; i++)
    __bx_region_add(g, &c->clip_rects[i]);
  return 0;
}

static int create_region(bx_req *r, uint32_t *bad) {
  static const uint8_t len[] = {[6] = 12, [7] = 16, [8] = 12, [9] = 12};
  if (r->len < 8 || (r->data != 5 && r->len != len[r->data]))
    return BX_BadLength;
  uint32_t id = R32(r, 4), src = r->data == 5 ? 0 : R32(r, 8);
  if (!__bx_id_ok(r->c, id)) {
    *bad = id;
    return BX_BadIDChoice;
  }
  bx_region g;
  int err = 0;
  *bad = src;
  switch (r->data) {
  case 5: err = read_rects(r, 8, &g); break;
  case 6: {
    bx_pixmap *p = __bx_lookup(src, BX_RES_PIXMAP);
    if (!p)
      return BX_BadPixmap;
    if (p->d.depth != 1)
      return BX_BadMatch;
    __bx_bitmap_region(p, 0, 0, &g);
    break;
  }
  case 7: {
    bx_window *w = __bx_window_get(r, src);
    if (!w)
      return BX_BadWindow;
    if (R8(r, 12) > 1) {
      *bad = R8(r, 12);
      return BX_BadValue;
    }
    err = __bx_shape_get(w, R8(r, 12), &g) < 0 ? BX_BadAlloc : 0;
    break;
  }
  case 8: {
    bx_gc *c = __bx_lookup(src, BX_RES_GC);
    if (!c)
      return BX_BadGC;
    err = gc_clip(c, &g);
    break;
  }
  default: {
    bx_picture *p = __bx_picture_get(src, bad, &err);
    if (!p)
      return err;
    err = p->d ? gc_clip(&p->clip, &g) : BX_BadMatch;
  }
  }
  return err ? err : reg_new(r, id, &g);
}

/* CopyRegion, UnionRegion, IntersectRegion, SubtractRegion */
static int combine(bx_req *r, uint32_t *bad) {
  if (r->len != (r->data == 12 ? 12 : 16))
    return BX_BadLength;
  int err = 0;
  bx_region *a = __bx_xfixes_region(R32(r, 4), bad, &err), *b = NULL, *d, g;
  if (a && r->data != 12)
    b = __bx_xfixes_region(R32(r, 8), bad, &err);
  if (err)
    return err;
  d = __bx_xfixes_region(R32(r, r->data == 12 ? 8 : 12), bad, &err);
  if (!d)
    return err;
  if (reg_copy(&g, a))
    return BX_BadAlloc;
  if (r->data == 13)
    for (int i = 0; i < b->n; i++)
      __bx_region_add(&g, &b->r[i]);
  else if (r->data == 14)
    __bx_region_intersect_region(&g, b);
  else if (r->data == 15)
    for (int i = 0; i < b->n; i++)
      __bx_region_subtract(&g, &b->r[i]);
  reg_replace(d, &g);
  return 0;
}

/* InvertRegion, TranslateRegion, RegionExtents, ExpandRegion, SetRegion */
static int modify(bx_req *r, uint32_t *bad) {
  static const uint8_t len[] = {[16] = 20, [17] = 12, [18] = 12, [28] = 20};
  if (r->data == 11 ? r->len < 8 : r->len != len[r->data])
    return BX_BadLength;
  int err = 0;
  bx_region *a = __bx_xfixes_region(R32(r, 4), bad, &err), *d = a, g;
  if (!a)
    return err;
  __bx_region_init(&g);
  switch (r->data) {
  case 11:
    err = read_rects(r, 8, &g);
    if (err)
      return err;
    break;
  case 16: {
    int x = (int16_t)R16(r, 8), y = (int16_t)R16(r, 10);
    bx_rect q = {x, y, x + R16(r, 12), y + R16(r, 14)};
    d = __bx_xfixes_region(R32(r, 16), bad, &err);
    if (!d)
      return err;
    __bx_region_add(&g, &q);
    for (int i = 0; i < a->n; i++)
      __bx_region_subtract(&g, &a->r[i]);
    break;
  }
  case 17: __bx_region_translate(a, (int16_t)R16(r, 8), (int16_t)R16(r, 10)); return 0;
  case 18: {
    d = __bx_xfixes_region(R32(r, 8), bad, &err);
    if (!d)
      return err;
    bx_rect q = __bx_region_extents(a);
    __bx_region_add(&g, &q);
    break;
  }
  case 28:
    d = __bx_xfixes_region(R32(r, 8), bad, &err);
    if (!d)
      return err;
    for (int i = 0; i < a->n; i++) {
      bx_rect q = a->r[i];
      q = (bx_rect){q.x1 - R16(r, 12), q.y1 - R16(r, 16), q.x2 + R16(r, 14), q.y2 + R16(r, 18)};
      __bx_region_add(&g, &q);
    }
    break;
  }
  reg_replace(d, &g);
  return 0;
}

static int fetch_region(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  int err = 0;
  bx_client *c = r->c;
  bx_region *g = __bx_xfixes_region(R32(r, 4), bad, &err);
  if (!g)
    return err;
  unsigned char *p = __bx_reply(c, (size_t)g->n * 8);
  if (!p)
    return 0;
  bx_rect e = __bx_region_extents(g);
  for (int i = -1; i < g->n; i++) {
    const bx_rect *q = i < 0 ? &e : &g->r[i];
    unsigned char *o = i < 0 ? p + 8 : p + 32 + 8 * i;
    bx_wr16(c, o, (uint32_t)q->x1);
    bx_wr16(c, o + 2, (uint32_t)q->y1);
    bx_wr16(c, o + 4, (uint32_t)(q->x2 - q->x1));
    bx_wr16(c, o + 6, (uint32_t)(q->y2 - q->y1));
  }
  return 0;
}

/* SetGCClipRegion, SetPictureClipRegion */
static int set_clip(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  int err = 0, n = -1;
  uint32_t id = R32(r, 4), rid = R32(r, 8);
  bx_picture *p = NULL;
  bx_gc *gc;
  if (r->data == 20) {
    gc = __bx_lookup(id, BX_RES_GC);
    *bad = id;
    if (!gc)
      return BX_BadGC;
  } else {
    p = __bx_picture_get(id, bad, &err);
    if (!p)
      return err;
    gc = &p->clip;
  }
  bx_rect *rects = NULL;
  if (rid) {
    bx_region *g = __bx_xfixes_region(rid, bad, &err);
    if (!g)
      return err;
    n = g->n;
    rects = malloc(sizeof *rects * (size_t)(n ? n : 1));
    if (!rects)
      return BX_BadAlloc;
    if (n)
      memcpy(rects, g->r, sizeof *rects * (size_t)n);
  }
  __bx_gc_set_clip(gc, rects, n, (int16_t)R16(r, 12), (int16_t)R16(r, 14));
  return 0;
}

static int set_window_shape(bx_req *r, uint32_t *bad) {
  if (r->len != 20)
    return BX_BadLength;
  int err = 0, kind = R8(r, 8);
  bx_window *w = __bx_window_get(r, R32(r, 4));
  if (!w) {
    *bad = R32(r, 4);
    return BX_BadWindow;
  }
  if (kind > 2) {
    *bad = (uint32_t)kind;
    return BX_BadValue;
  }
  if (!R32(r, 16))
    return __bx_shape_set(w, kind, NULL);
  bx_region *s = __bx_xfixes_region(R32(r, 16), bad, &err), g;
  if (!s)
    return err;
  if (reg_copy(&g, s))
    return BX_BadAlloc;
  __bx_region_translate(&g, (int16_t)R16(r, 12), (int16_t)R16(r, 14));
  return __bx_shape_set(w, kind, &g);
}

/* ---- selections and cursors: who listens ---- */

typedef struct listener {
  struct listener *next;
  bx_client *c;
  uint32_t window, atom, mask;   /* atom 0: cursor changes */
} listener;
static listener *listeners;

static int listen_set(bx_client *c, uint32_t window, uint32_t atom, uint32_t mask) {
  listener **p = &listeners;
  while (*p && ((*p)->c != c || (*p)->window != window || (*p)->atom != atom))
    p = &(*p)->next;
  if (!mask) {
    listener *l = *p;
    if (l) {
      *p = l->next;
      free(l);
    }
    return 0;
  }
  if (!*p) {
    *p = calloc(1, sizeof **p);
    if (!*p)
      return BX_BadAlloc;
    (*p)->c = c;
    (*p)->window = window;
    (*p)->atom = atom;
  }
  (*p)->mask = mask;
  return 0;
}

static int select_events(bx_req *r, uint32_t *bad) {
  int sel = r->data == 2;
  if (r->len != (sel ? 16 : 12))
    return BX_BadLength;
  uint32_t wid = R32(r, 4), atom = sel ? R32(r, 8) : 0, mask = R32(r, sel ? 12 : 8);
  if (!__bx_window_get(r, wid)) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (sel && !__bx_atom_valid(atom)) {
    *bad = atom;
    return BX_BadAtom;
  }
  if (mask & ~(sel ? 7u : 1u)) {
    *bad = mask;
    return BX_BadValue;
  }
  return listen_set(r->c, wid, atom, mask);
}

void __bx_xfixes_selection(uint32_t atom, uint32_t owner, int why, uint32_t seltime) {
  if (!listeners)
    return;
  uint32_t now = __bx_time();
  for (listener *l = listeners; l; l = l->next) {
    if (l->atom != atom || !(l->mask & 1u << why))
      continue;
    unsigned char ev[32] = {XFIXES_EVENT, (unsigned char)why};
    bx_put32le(ev + 4, l->window);
    bx_put32le(ev + 8, owner);
    bx_put32le(ev + 12, atom);
    bx_put32le(ev + 16, now);
    bx_put32le(ev + 20, seltime);
    __bx_event(l->c, ev);
  }
}

void __bx_xfixes_cursor(const bx_cursor *cu) {
  if (!listeners)
    return;
  uint32_t now = __bx_time();
  for (listener *l = listeners; l; l = l->next) {
    if (l->atom)
      continue;
    unsigned char ev[32] = {XFIXES_EVENT + 1, 0};
    bx_put32le(ev + 4, l->window);
    bx_put32le(ev + 8, cu ? cu->serial : 1);
    bx_put32le(ev + 12, now);
    bx_put32le(ev + 16, cu ? cu->name : 0);
    __bx_event(l->c, ev);
  }
}

/* ---- cursors ---- */

typedef struct hide {
  struct hide *next;
  bx_client *c;
  int n;
} hide;
static hide *hides;

int __bx_cursor_hidden(void) { return hides != NULL; }

static int show_hide(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  if (!__bx_window_get(r, wid)) {
    *bad = wid;
    return BX_BadWindow;
  }
  hide **p = &hides;
  while (*p && (*p)->c != r->c)
    p = &(*p)->next;
  if (r->data == 29) {
    if (!*p) {
      *p = calloc(1, sizeof **p);
      if (!*p)
        return BX_BadAlloc;
      (*p)->c = r->c;
    }
    (*p)->n++;
  } else {
    hide *h = *p;
    if (!h)
      return BX_BadMatch;
    if (--h->n == 0) {
      *p = h->next;
      free(h);
    }
  }
  if (__bx.pointer_win)
    __bx_host_cursor(__bx.pointer_win);
  return 0;
}

static bx_cursor *cur_get(uint32_t id, uint32_t *bad) {
  bx_cursor *cu = __bx_lookup(id, BX_RES_CURSOR);
  if (!cu)
    *bad = id;
  return cu;
}

static int cursor_image(bx_req *r) {
  if (r->len != 4)
    return BX_BadLength;
  bx_client *c = r->c;
  bx_cursor *cu = __bx_cursor_current();
  int w = 0, h = 0, hx = 0, hy = 0, nl = 0;
  uint32_t *px = __bx_cursor_image(cu, &w, &h, &hx, &hy);
  if (!px)
    w = h = 0;
  const char *name = r->data == 25 && cu && cu->name ? __bx_atom_name(cu->name, &nl) : NULL;
  size_t n = (size_t)w * (size_t)h;
  unsigned char *p = __bx_reply(c, n * 4 + ((size_t)nl + 3) / 4 * 4);
  if (p) {
    bx_wr16(c, p + 8, (uint32_t)__bx.ptr_x);
    bx_wr16(c, p + 10, (uint32_t)__bx.ptr_y);
    bx_wr16(c, p + 12, (uint32_t)w);
    bx_wr16(c, p + 14, (uint32_t)h);
    bx_wr16(c, p + 16, (uint32_t)hx);
    bx_wr16(c, p + 18, (uint32_t)hy);
    bx_wr32(c, p + 20, cu ? cu->serial : 1);
    if (r->data == 25) {
      bx_wr32(c, p + 24, cu ? cu->name : 0);
      bx_wr16(c, p + 28, (uint32_t)nl);
    }
    for (size_t i = 0; i < n; i++)
      bx_wr32(c, p + 32 + 4 * i, px[i]);
    if (nl)
      memcpy(p + 32 + 4 * n, name, (size_t)nl);
  }
  free(px);
  return 0;
}

static int cursor_name(bx_req *r, uint32_t *bad) {   /* SetCursorName, GetCursorName */
  if (r->len < (r->data == 23 ? 12 : 8))
    return BX_BadLength;
  bx_cursor *cu = cur_get(R32(r, 4), bad);
  if (!cu)
    return BX_BadCursor;
  if (r->data == 23) {
    size_t n = R16(r, 8);
    if (r->len != 12 + ((n + 3) & ~(size_t)3))
      return BX_BadLength;
    uint32_t a = __bx_atom((const char *)r->p + 12, (int)n, 0);
    if (!a)
      return BX_BadAlloc;
    cu->name = a;
    return 0;
  }
  int n = 0;
  const char *s = cu->name ? __bx_atom_name(cu->name, &n) : NULL;
  unsigned char *p = __bx_reply(r->c, ((size_t)n + 3) & ~(size_t)3);
  if (p) {
    bx_wr32(r->c, p + 8, cu->name);
    bx_wr16(r->c, p + 12, (uint32_t)n);
    if (n)
      memcpy(p + 32, s, (size_t)n);
  }
  return 0;
}

typedef struct rename {
  bx_cursor *src;
  uint32_t name;
} renaming;

static void change_named(bx_res *x, void *arg) {
  renaming *a = arg;
  bx_cursor *cu = (bx_cursor *)x;
  if (x->type == BX_RES_CURSOR && cu->name == a->name && cu != a->src)
    __bx_cursor_become(cu, a->src);
}

static int change_cursor(bx_req *r, uint32_t *bad) {   /* ChangeCursor, ChangeCursorByName */
  if (r->data == 26 ? r->len != 12 : r->len < 12)
    return BX_BadLength;
  bx_cursor *s = cur_get(R32(r, 4), bad);
  if (!s)
    return BX_BadCursor;
  if (r->data == 26) {
    bx_cursor *d = cur_get(R32(r, 8), bad);
    if (!d)
      return BX_BadCursor;
    if (d != s)
      __bx_cursor_become(d, s);
  } else {
    size_t n = R16(r, 8);
    if (r->len != 12 + ((n + 3) & ~(size_t)3))
      return BX_BadLength;
    renaming a = {s, __bx_atom((const char *)r->p + 12, (int)n, 1)};
    if (a.name)
      __bx_each_resource(change_named, &a);
  }
  if (__bx.pointer_win)
    __bx_host_cursor(__bx.pointer_win);
  return 0;
}

/* ---- the extension ---- */

static void client_gone(bx_client *c) {
  for (listener **p = &listeners; *p;)
    if ((*p)->c == c) {
      listener *l = *p;
      *p = l->next;
      free(l);
    } else {
      p = &(*p)->next;
    }
  for (hide **p = &hides; *p; p = &(*p)->next)
    if ((*p)->c == c) {
      hide *h = *p;
      *p = h->next;
      free(h);
      if (__bx.pointer_win)
        __bx_host_cursor(__bx.pointer_win);
      break;
    }
}

static void window_gone(bx_window *w) {
  for (listener **p = &listeners; *p;)
    if ((*p)->window == w->d.r.id) {
      listener *l = *p;
      *p = l->next;
      free(l);
    } else {
      p = &(*p)->next;
    }
}

static int dispatch(bx_req *r, uint32_t *bad) {
  int err = 0;
  switch (r->data) {
  case 0: {
    if (r->len != 12)
      return BX_BadLength;
    uint32_t major = R32(r, 4), minor = R32(r, 8);
    if (major >= 4) {   /* the lower of both versions */
      major = 4;
      minor = 0;
    }
    unsigned char *p = __bx_reply(r->c, 0);
    if (p) {
      bx_wr32(r->c, p + 8, major);
      bx_wr32(r->c, p + 12, minor);
    }
    return 0;
  }
  case 1: {   /* ChangeSaveSet: checked only, as the core request */
    if (r->len != 12)
      return BX_BadLength;
    bx_window *w = __bx_window_get(r, R32(r, 8));
    if (!w) {
      *bad = R32(r, 8);
      return BX_BadWindow;
    }
    if (w->d.r.owner == r->c)
      return BX_BadMatch;
    for (int i = 4; i < 7; i++)
      if (R8(r, i) > 1) {
        *bad = R8(r, i);
        return BX_BadValue;
      }
    return 0;
  }
  case 2:
  case 3: return select_events(r, bad);
  case 4:
  case 25: return cursor_image(r);
  case 5:
  case 6:
  case 7:
  case 8:
  case 9: return create_region(r, bad);
  case 10: {
    if (r->len != 8)
      return BX_BadLength;
    regres *p = __bx_lookup(R32(r, 4), BX_RES_REGION);
    if (!p) {
      *bad = R32(r, 4);
      return XFIXES_ERROR;
    }
    __bx_xres_free(&p->x);
    return err;
  }
  case 12:
  case 13:
  case 14:
  case 15: return combine(r, bad);
  case 11:
  case 16:
  case 17:
  case 18:
  case 28: return modify(r, bad);
  case 19: return fetch_region(r, bad);
  case 20:
  case 22: return set_clip(r, bad);
  case 21: return set_window_shape(r, bad);
  case 23:
  case 24: return cursor_name(r, bad);
  case 26:
  case 27: return change_cursor(r, bad);
  case 29:
  case 30: return show_hide(r, bad);
  }
  return BX_BadRequest;
}

static const char *const layouts[] = {"44444", "4444"};

const bx_ext __bx_ext_xfixes = {.name = "XFIXES", .major = 133, .first_event = XFIXES_EVENT, .nevents = 2,
                                .first_error = XFIXES_ERROR, .dispatch = dispatch, .client_gone = client_gone,
                                .window_gone = window_gone, .ev_layout = layouts};
