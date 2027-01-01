/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_damage.c - BX: the DAMAGE extension 1.1.
 *
 * Every drawing operation reports the bounding box of what it changed: for
 * windows from __bx_host_damage (all drawing into a backing store ends
 * there), for pixmaps from the end of the request. A damage on a window
 * also sees the drawing of its inferiors. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

#define DAMAGE_EVENT 68
#define DAMAGE_ERROR 135

enum { Raw, Delta, BoundingBox, NonEmpty };

typedef struct bx_damage {
  bx_xres x;
  struct bx_damage *next;
  bx_drawable *d;
  int level;
  bx_region g;          /* damaged and not yet subtracted, in drawable coordinates */
} bx_damage;

static bx_damage *list;
int __bx_ndamage;

static void put_rect(unsigned char *p, const bx_rect *b) {
  bx_put32le(p, (uint32_t)(b->x1 & 0xffff) | (uint32_t)b->y1 << 16);
  bx_put32le(p + 4, (uint32_t)(b->x2 - b->x1) & 0xffff | (uint32_t)(b->y2 - b->y1) << 16);
}

static void notify(bx_damage *m, const bx_rect *r, int n) {
  bx_drawable *d = m->d;
  bx_rect geo = {0, 0, d->width, d->height}, all = geo;
  if (d->is_window) {
    bx_window *w = (bx_window *)d;
    geo = (bx_rect){w->x, w->y, w->x + d->width, w->y + d->height};
  }
  if (m->level == NonEmpty) {   /* no details */
    r = &all;
    n = 1;
  }
  uint32_t t = __bx_time();
  for (int i = 0; i < n; i++) {
    unsigned char ev[32] = {DAMAGE_EVENT, (unsigned char)(m->level | (i + 1 < n ? 0x80 : 0))};
    bx_put32le(ev + 4, d->r.id);
    bx_put32le(ev + 8, m->x.r.id);
    bx_put32le(ev + 12, t);
    put_rect(ev + 16, &r[i]);
    put_rect(ev + 24, &geo);
    if (m->x.r.owner)
      __bx_event(m->x.r.owner, ev);
  }
}

/* g (drawable coordinates, canonical) was drawn */
static void report(bx_damage *m, const bx_region *g) {
  if (!g->n)
    return;
  if (m->level == Raw) {
    notify(m, g->r, g->n);
    return;
  }
  int was = m->g.n;
  bx_rect old = __bx_region_extents(&m->g);
  bx_region fresh;
  __bx_region_init(&fresh);
  for (int i = 0; i < g->n; i++)
    __bx_region_add(&fresh, &g->r[i]);
  for (int i = 0; i < m->g.n && fresh.n; i++)
    __bx_region_subtract(&fresh, &m->g.r[i]);
  if (fresh.n) {
    __bx_region_canon(&fresh);
    for (int i = 0; i < fresh.n; i++)
      __bx_region_add(&m->g, &fresh.r[i]);
    __bx_region_canon(&m->g);
    if (m->level == Delta) {
      notify(m, fresh.r, fresh.n);
    } else if (m->level == BoundingBox) {
      bx_rect b = __bx_region_extents(&m->g);
      if (!was || memcmp(&b, &old, sizeof b))
        notify(m, &b, 1);
    } else if (!was) {
      notify(m, NULL, 0);
    }
  }
  __bx_region_free(&fresh);
}

void __bx_damage_pixmap(bx_drawable *d, const bx_rect *r) {
  bx_region g = {(bx_rect *)r, 1, 1};
  for (bx_damage *m = list; m; m = m->next)
    if (m->d == d)
      report(m, &g);
}

/* r of a host's backing store was drawn */
void __bx_damage_host(bx_window *top, const bx_rect *r) {
  for (bx_damage *m = list; m; m = m->next) {
    if (!m->d->is_window || __bx_toplevel((bx_window *)m->d) != top)
      continue;
    bx_window *w = (bx_window *)m->d;
    int ox, oy;
    __bx_host_offset(w, &ox, &oy);
    bx_region g;
    if (__bx_visible_region(w, 1, &g) < 0)
      continue;
    bx_rect q = {r->x1 - ox, r->y1 - oy, r->x2 - ox, r->y2 - oy};
    __bx_region_intersect(&g, &q);
    __bx_region_canon(&g);
    report(m, &g);
    __bx_region_free(&g);
  }
}

static void destroy(bx_xres *x) {
  bx_damage *m = (bx_damage *)x;
  for (bx_damage **p = &list; *p; p = &(*p)->next)
    if (*p == m) {
      *p = m->next;
      __bx_ndamage--;
      break;
    }
  __bx_region_free(&m->g);
  free(m);
}

void __bx_damage_drawable_gone(bx_drawable *d) {
  for (bx_damage *m = list, *n; m; m = n) {
    n = m->next;
    if (m->d == d)
      __bx_xres_free(&m->x);
  }
}

static void window_gone(bx_window *w) {
  if (__bx_ndamage)
    __bx_damage_drawable_gone(&w->d);
}

static int create(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t id = R32(r, 4), did = R32(r, 8);
  int level = R8(r, 12), err = 0;
  if (!__bx_id_ok(r->c, id)) {
    *bad = id;
    return BX_BadIDChoice;
  }
  bx_drawable *d = __bx_drawable_get(r, did, &err);
  if (!d) {
    *bad = did;
    return err;
  }
  if (level > NonEmpty) {
    *bad = (uint32_t)level;
    return BX_BadValue;
  }
  bx_damage *m = calloc(1, sizeof *m);
  if (!m)
    return BX_BadAlloc;
  m->d = d;
  m->level = level;
  if (__bx_xres_add(r->c, &m->x, id, BX_RES_DAMAGE, destroy) < 0) {
    free(m);
    return BX_BadAlloc;
  }
  m->next = list;
  list = m;
  __bx_ndamage++;
  if (d->is_window) {   /* all of a window counts as damaged at first */
    bx_region g;
    if (__bx_visible_region((bx_window *)d, 1, &g) == 0) {
      report(m, &g);
      __bx_region_free(&g);
    }
  }
  return 0;
}

static bx_damage *get(uint32_t id, uint32_t *bad) {
  bx_damage *m = __bx_lookup(id, BX_RES_DAMAGE);
  if (!m)
    *bad = id;
  return m;
}

static int subtract(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  bx_damage *m = get(R32(r, 4), bad);
  if (!m)
    return DAMAGE_ERROR;
  int err = 0;
  bx_region *repair = NULL, *parts = NULL;
  if (R32(r, 8) && !(repair = __bx_xfixes_region(R32(r, 8), bad, &err)))
    return err;
  if (R32(r, 12) && !(parts = __bx_xfixes_region(R32(r, 12), bad, &err)))
    return err;
  if (m->level == Raw)
    return 0;
  bx_region old = m->g;
  __bx_region_init(&m->g);
  if (repair) {
    for (int i = 0; i < old.n; i++)
      __bx_region_add(&m->g, &old.r[i]);
    for (int i = 0; i < repair->n; i++)
      __bx_region_subtract(&m->g, &repair->r[i]);
    __bx_region_canon(&m->g);
    if (parts)
      __bx_region_intersect_region(&old, repair);
  }
  if (parts) {
    __bx_region_free(parts);
    *parts = old;
  } else {
    __bx_region_free(&old);
  }
  if (m->g.n) {   /* what is left is reported again */
    if (m->level == BoundingBox) {
      bx_rect b = __bx_region_extents(&m->g);
      notify(m, &b, 1);
    } else {
      notify(m, m->g.r, m->g.n);
    }
  }
  return 0;
}

static int dispatch(bx_req *r, uint32_t *bad) {
  bx_client *c = r->c;
  switch (r->data) {
  case 0: {
    if (r->len != 12)
      return BX_BadLength;
    unsigned char *p = __bx_reply(c, 0);
    if (p) {
      bx_wr32(c, p + 8, 1);
      bx_wr32(c, p + 12, 1);
    }
    return 0;
  }
  case 1: return create(r, bad);
  case 2: {
    if (r->len != 8)
      return BX_BadLength;
    bx_damage *m = get(R32(r, 4), bad);
    if (!m)
      return DAMAGE_ERROR;
    __bx_xres_free(&m->x);
    return 0;
  }
  case 3: return subtract(r, bad);
  case 4: {   /* Add: the client drew by other means */
    if (r->len != 12)
      return BX_BadLength;
    int err = 0;
    bx_drawable *d = __bx_drawable_get(r, R32(r, 4), &err);
    if (!d) {
      *bad = R32(r, 4);
      return err;
    }
    bx_region *g = __bx_xfixes_region(R32(r, 8), bad, &err);
    if (!g)
      return err;
    bx_window *top = d->is_window ? __bx_toplevel((bx_window *)d) : NULL;
    int ox = 0, oy = 0;
    if (top)
      __bx_host_offset((bx_window *)d, &ox, &oy);
    for (int i = 0; i < g->n; i++) {
      bx_rect q = g->r[i];
      q = (bx_rect){q.x1 + ox, q.y1 + oy, q.x2 + ox, q.y2 + oy};
      if (top)
        __bx_damage_host(top, &q);
      else if (!d->is_window)
        __bx_damage_pixmap(d, &q);
    }
    return 0;
  }
  }
  return BX_BadRequest;
}

static const char *const layouts[] = {"44422222222"};

const bx_ext __bx_ext_damage = {.name = "DAMAGE", .major = 134, .first_event = DAMAGE_EVENT, .nevents = 1,
                                .first_error = DAMAGE_ERROR, .dispatch = dispatch, .window_gone = window_gone,
                                .ev_layout = layouts};
