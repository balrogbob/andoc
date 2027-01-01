/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_window.c - BX: regions, the window tree, window requests, exposures,
 * event selection/delivery/propagation, pointer and keyboard input, grabs,
 * focus, and the built-in window-manager behaviour for top-levels. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

#define ROOT_ID 0x00000100u
#define DEFAULT_CMAP 0x00000020u
#define ROOT_VISUAL 0x00000021u
#define ARGB_VISUAL 0x00000022u

/* ---- regions ---- */

void __bx_region_init(bx_region *g) {
  g->r = NULL;
  g->n = g->cap = 0;
}

void __bx_region_free(bx_region *g) {
  free(g->r);
  __bx_region_init(g);
}

int __bx_region_add(bx_region *g, const bx_rect *r) {
  if (r->x1 >= r->x2 || r->y1 >= r->y2)
    return 0;
  if (g->n == g->cap) {
    int nc = g->cap ? g->cap * 2 : 8;
    bx_rect *n = realloc(g->r, sizeof *n * (size_t)nc);
    if (!n)
      return -1;
    g->r = n;
    g->cap = nc;
  }
  g->r[g->n++] = *r;
  return 0;
}

void __bx_region_subtract(bx_region *g, const bx_rect *s) {
  if (s->x1 >= s->x2 || s->y1 >= s->y2)
    return;
  int n = g->n;
  for (int i = 0; i < n; i++) {
    bx_rect a = g->r[i];
    if (a.x2 <= s->x1 || a.x1 >= s->x2 || a.y2 <= s->y1 || a.y1 >= s->y2)
      continue;
    /* replace a by up to four pieces */
    g->r[i] = g->r[n - 1];
    g->r[n - 1] = g->r[g->n - 1];
    g->n--;
    n--;
    i--;
    bx_rect p;
    if (a.y1 < s->y1) {
      p = (bx_rect){a.x1, a.y1, a.x2, s->y1};
      __bx_region_add(g, &p);
    }
    if (a.y2 > s->y2) {
      p = (bx_rect){a.x1, s->y2, a.x2, a.y2};
      __bx_region_add(g, &p);
    }
    int y1 = a.y1 > s->y1 ? a.y1 : s->y1, y2 = a.y2 < s->y2 ? a.y2 : s->y2;
    if (a.x1 < s->x1) {
      p = (bx_rect){a.x1, y1, s->x1, y2};
      __bx_region_add(g, &p);
    }
    if (a.x2 > s->x2) {
      p = (bx_rect){s->x2, y1, a.x2, y2};
      __bx_region_add(g, &p);
    }
  }
}

void __bx_region_intersect(bx_region *g, const bx_rect *s) {
  int k = 0;
  for (int i = 0; i < g->n; i++) {
    bx_rect a = g->r[i];
    if (a.x1 < s->x1)
      a.x1 = s->x1;
    if (a.y1 < s->y1)
      a.y1 = s->y1;
    if (a.x2 > s->x2)
      a.x2 = s->x2;
    if (a.y2 > s->y2)
      a.y2 = s->y2;
    if (a.x1 < a.x2 && a.y1 < a.y2)
      g->r[k++] = a;
  }
  g->n = k;
}

void __bx_region_intersect_region(bx_region *g, const bx_region *h) {
  bx_region out;
  __bx_region_init(&out);
  for (int i = 0; i < g->n; i++)
    for (int j = 0; j < h->n; j++) {
      bx_rect a = g->r[i], b = h->r[j];
      bx_rect c = {a.x1 > b.x1 ? a.x1 : b.x1, a.y1 > b.y1 ? a.y1 : b.y1, a.x2 < b.x2 ? a.x2 : b.x2,
                   a.y2 < b.y2 ? a.y2 : b.y2};
      __bx_region_add(&out, &c);
    }
  free(g->r);
  *g = out;
  __bx_region_canon(g);
}

void __bx_region_translate(bx_region *g, int dx, int dy) {
  for (int i = 0; i < g->n; i++) {
    g->r[i].x1 += dx;
    g->r[i].x2 += dx;
    g->r[i].y1 += dy;
    g->r[i].y2 += dy;
  }
}

static int cmp_int(const void *a, const void *b) {
  int x = *(const int *)a, y = *(const int *)b;
  return x < y ? -1 : x > y;
}

static int cmp_iv(const void *a, const void *b) {
  const int *x = a, *y = b;
  return x[0] < y[0] ? -1 : x[0] > y[0];
}

void __bx_region_canon(bx_region *g) {
  if (g->n <= 1)
    return;
  int ny = 0;
  int *ys = malloc(sizeof(int) * (size_t)g->n * 2);
  int *iv = malloc(sizeof(int) * (size_t)g->n * 2);
  if (!ys || !iv) {
    free(ys);
    free(iv);
    return;
  }
  for (int i = 0; i < g->n; i++) {
    ys[ny++] = g->r[i].y1;
    ys[ny++] = g->r[i].y2;
  }
  qsort(ys, (size_t)ny, sizeof(int), cmp_int);
  int k = 0;
  for (int i = 0; i < ny; i++)
    if (!k || ys[k - 1] != ys[i])
      ys[k++] = ys[i];
  ny = k;
  bx_region out;
  __bx_region_init(&out);
  int prev_start = -1, prev_n = 0;   /* the previous band's rectangles in out */
  for (int b = 0; b + 1 < ny; b++) {
    int y1 = ys[b], y2 = ys[b + 1];
    int m = 0;
    for (int i = 0; i < g->n; i++)
      if (g->r[i].y1 <= y1 && g->r[i].y2 >= y2) {
        iv[2 * m] = g->r[i].x1;
        iv[2 * m + 1] = g->r[i].x2;
        m++;
      }
    if (!m) {
      prev_start = -1;
      continue;
    }
    qsort(iv, (size_t)m, sizeof(int) * 2, cmp_iv);
    int start = out.n;
    int cx1 = iv[0], cx2 = iv[1];
    for (int i = 1; i <= m; i++) {
      if (i < m && iv[2 * i] <= cx2) {
        if (iv[2 * i + 1] > cx2)
          cx2 = iv[2 * i + 1];
        continue;
      }
      bx_rect r = {cx1, y1, cx2, y2};
      __bx_region_add(&out, &r);
      if (i < m) {
        cx1 = iv[2 * i];
        cx2 = iv[2 * i + 1];
      }
    }
    int cnt = out.n - start;
    /* merge with the band above when it touches and has the same x extents */
    if (prev_start >= 0 && prev_n == cnt && out.r[prev_start].y2 == y1) {
      int same = 1;
      for (int i = 0; i < cnt; i++)
        if (out.r[prev_start + i].x1 != out.r[start + i].x1 || out.r[prev_start + i].x2 != out.r[start + i].x2)
          same = 0;
      if (same) {
        for (int i = 0; i < cnt; i++)
          out.r[prev_start + i].y2 = y2;
        out.n = start;
        continue;
      }
    }
    prev_start = start;
    prev_n = cnt;
  }
  free(ys);
  free(iv);
  free(g->r);
  *g = out;
}

/* ---- the tree ---- */

static bx_window *root;

void __bx_windows_init(void) {
  if (root)
    return;
  int w, h, mmw, mmh, vx, vy;
  __bx_host_screen(&w, &h, &mmw, &mmh, &vx, &vy);
  __bx.sw = w;
  __bx.sh = h;
  __bx.mmw = mmw;
  __bx.mmh = mmh;
  __bx.vx = vx;
  __bx.vy = vy;
  __bx.root_visual = ROOT_VISUAL;
  __bx.argb_visual = ARGB_VISUAL;
  __bx.default_cmap = DEFAULT_CMAP;
  root = calloc(1, sizeof *root);
  if (!root)
    return;
  root->d.r.id = ROOT_ID;
  root->d.r.type = BX_RES_WINDOW;
  root->d.depth = 24;
  root->d.is_window = 1;
  root->d.width = w;
  root->d.height = h;
  root->cls = 1;
  root->visual = ROOT_VISUAL;
  root->mapped = 1;
  root->bg_mode = 1;
  root->border_mode = 1;
  root->win_gravity = 1;
  root->backing_planes = 0xffffffffu;
  root->colormap = DEFAULT_CMAP;
  __bx_add(&root->d.r);
  __bx.root = root;
  __bx.focus = 1;   /* PointerRoot */
  __bx.focus_revert = 1;
  __bx.pointer_win = root;
}

bx_window *__bx_window_get(bx_req *r, uint32_t id) {
  (void)r;
  bx_window *w = __bx_lookup(id, BX_RES_WINDOW);
  return w && !w->destroyed ? w : NULL;
}

bx_window *__bx_toplevel(bx_window *w) {
  if (!w || w == root)
    return NULL;
  while (w->parent && w->parent != root)
    w = w->parent;
  return w->parent == root ? w : NULL;
}

int __bx_viewable(bx_window *w) {
  for (; w; w = w->parent)
    if (!w->mapped)
      return 0;
  return 1;
}

void __bx_abs_origin(bx_window *w, int *x, int *y) {
  int ax = 0, ay = 0;
  for (; w && w != root; w = w->parent) {
    ax += w->x + w->bw;
    ay += w->y + w->bw;
  }
  *x = ax;
  *y = ay;
}

void __bx_host_offset(bx_window *w, int *x, int *y) {
  int ax = 0, ay = 0;
  for (; w && w->parent && w->parent != root; w = w->parent) {
    ax += w->x + w->bw;
    ay += w->y + w->bw;
  }
  *x = ax;
  *y = ay;
}

static int is_inferior(bx_window *w, bx_window *anc) {
  for (w = w ? w->parent : NULL; w; w = w->parent)
    if (w == anc)
      return 1;
  return 0;
}

/* outer rectangle (border included) of w in its parent's interior coordinates */
static bx_rect outer_rect(bx_window *w) {
  bx_rect r = {w->x, w->y, w->x + w->d.width + 2 * w->bw, w->y + w->d.height + 2 * w->bw};
  return r;
}

/* takes w's outer area, at (dx, dy) + its place in the parent, out of g */
static void subtract_outer(bx_region *g, bx_window *w, int dx, int dy) {
  bx_rect r = outer_rect(w);
  r = (bx_rect){r.x1 + dx, r.y1 + dy, r.x2 + dx, r.y2 + dy};
  if (!w->shape || !w->shape->set[BX_SHAPE_BOUNDING]) {
    __bx_region_subtract(g, &r);
    return;
  }
  const bx_region *s = &w->shape->g[BX_SHAPE_BOUNDING];
  int ox = dx + w->x + w->bw, oy = dy + w->y + w->bw;
  for (int i = 0; i < s->n; i++) {
    bx_rect q = {s->r[i].x1 + ox, s->r[i].y1 + oy, s->r[i].x2 + ox, s->r[i].y2 + oy};
    if (q.x1 < r.x1) q.x1 = r.x1;
    if (q.y1 < r.y1) q.y1 = r.y1;
    if (q.x2 > r.x2) q.x2 = r.x2;
    if (q.y2 > r.y2) q.y2 = r.y2;
    __bx_region_subtract(g, &q);
  }
}

/* restricts g to w's bounding shape, and its clip shape if clip; w's
 * interior is at (ox, oy) */
static void clip_to_shape(bx_region *g, bx_window *w, int clip, int ox, int oy) {
  for (int k = 0; k <= clip && w->shape; k++)
    if (w->shape->set[k]) {
      __bx_region_translate(g, -ox, -oy);
      __bx_region_intersect_region(g, &w->shape->g[k]);
      __bx_region_translate(g, ox, oy);
    }
}

int __bx_visible_region(bx_window *w, int include_inferiors, bx_region *out) {
  __bx_region_init(out);
  if (!w || w == root || !__bx_viewable(w))
    return 0;
  int ox, oy;
  __bx_host_offset(w, &ox, &oy);
  bx_rect r = {ox, oy, ox + w->d.width, oy + w->d.height};
  if (__bx_region_add(out, &r) < 0)
    return -1;
  clip_to_shape(out, w, 1, ox, oy);
  /* clip by every ancestor's interior and by mapped siblings above each level */
  for (bx_window *x = w; x->parent; x = x->parent) {
    bx_window *p = x->parent;
    int px = 0, py = 0;
    if (p != root) {
      __bx_host_offset(p, &px, &py);
      bx_rect pr = {px, py, px + p->d.width, py + p->d.height};
      __bx_region_intersect(out, &pr);
      clip_to_shape(out, p, 1, px, py);
    } else {
      break;   /* top-levels do not clip each other: each has its own surface */
    }
    for (bx_window *s = x->next; s; s = s->next)
      if (s->mapped && s->cls == 1)
        subtract_outer(out, s, px, py);
  }
  if (!include_inferiors)
    for (bx_window *c = w->first; c; c = c->next)
      if (c->mapped && c->cls == 1)
        subtract_outer(out, c, ox, oy);
  __bx_region_translate(out, -ox, -oy);
  __bx_region_canon(out);
  return 0;
}

/* ---- event delivery ---- */

static uint32_t window_masks(bx_window *w) {
  uint32_t m = 0;
  for (bx_evsel *s = w->sel; s; s = s->next)
    m |= s->mask;
  return m;
}

static bx_evsel *sel_of(bx_window *w, bx_client *c) {
  for (bx_evsel *s = w->sel; s; s = s->next)
    if (s->c == c)
      return s;
  return NULL;
}

int __bx_deliver(bx_window *w, uint32_t mask, unsigned char *ev, bx_client *skip) {
  int n = 0;
  for (bx_evsel *s = w->sel; s; s = s->next)
    if ((s->mask & mask) && s->c != skip) {
      __bx_event(s->c, ev);
      n++;
    }
  return n;
}

/* the event's first window field is the "event" window: StructureNotify
 * goes to w itself, SubstructureNotify to its parent */
void __bx_structure_event(bx_window *w, unsigned char *ev) {
  bx_put32le(ev + 4, w->d.r.id);
  __bx_deliver(w, BX_StructureNotifyMask, ev, NULL);
  if (w->parent) {
    bx_put32le(ev + 4, w->parent->d.r.id);
    __bx_deliver(w->parent, BX_SubstructureNotifyMask, ev, NULL);
  }
}

/* a client other than `c` that redirects substructure of p */
static bx_client *redirector(bx_window *p, bx_client *c, uint32_t mask) {
  if (!p)
    return NULL;
  for (bx_evsel *s = p->sel; s; s = s->next)
    if ((s->mask & mask) && s->c != c)
      return s->c;
  return NULL;
}

/* ---- painting and exposure ---- */

static void bg_source(bx_window *w, uint32_t *pixel, bx_pixmap **tile, int *tx, int *ty, int *none) {
  bx_window *src = w;
  while (src->bg_mode == 3 && src->parent)
    src = src->parent;
  *none = src->bg_mode == 0 || src->bg_mode == 3;
  *pixel = src->bg_pixel;
  *tile = src->bg_mode == 2 ? src->bg_pixmap : NULL;
  /* the tile origin is the origin of the window that owns the background */
  int ox, oy, sx, sy;
  __bx_host_offset(w, &ox, &oy);
  __bx_host_offset(src, &sx, &sy);
  *tx = sx - ox;
  *ty = sy - oy;
}

void __bx_paint_background(bx_window *w, const bx_rect *r) {
  if (w->cls != 1 || w == root)
    return;
  uint32_t pixel;
  bx_pixmap *tile;
  int tx, ty, none;
  bg_source(w, &pixel, &tile, &tx, &ty, &none);
  if (none)
    return;
  __bx_fill_window(w, r, 1, pixel, tile, tx, ty);
}

/* paints the border of w (all of it that is visible at the parent's level) */
static void paint_border(bx_window *w) {
  if ((!w->bw && !w->shape) || w->cls != 1 || !w->parent || w->parent == root || !__bx_viewable(w))
    return;
  bx_region g;
  /* the parent's visible region including inferiors, restricted to w's
   * outer rect minus its interior */
  if (__bx_visible_region(w->parent, 1, &g) < 0)
    return;
  bx_rect o = outer_rect(w);
  __bx_region_intersect(&g, &o);
  bx_rect in = {w->x + w->bw, w->y + w->bw, w->x + w->bw + w->d.width, w->y + w->bw + w->d.height};
  if (w->shape && (w->shape->set[BX_SHAPE_BOUNDING] || w->shape->set[BX_SHAPE_CLIP])) {
    /* the border is what is in the bounding shape but not in the clip shape */
    bx_region c;
    __bx_region_init(&c);
    __bx_region_add(&c, &in);
    clip_to_shape(&c, w, 1, in.x1, in.y1);
    clip_to_shape(&g, w, 0, in.x1, in.y1);
    for (int i = 0; i < c.n; i++)
      __bx_region_subtract(&g, &c.r[i]);
    __bx_region_free(&c);
  } else {
    __bx_region_subtract(&g, &in);
  }
  for (bx_window *s = w->next; s; s = s->next)
    if (s->mapped && s->cls == 1)
      subtract_outer(&g, s, 0, 0);
  /* the region is in parent coordinates: fill via the parent with the
   * border colour (parent clip already applied) */
  if (g.n) {
    if (w->border_mode == 2 && w->border_pixmap)
      __bx_fill_window(w->parent, g.r, g.n, 0, w->border_pixmap, w->x + w->bw, w->y + w->bw);
    else
      __bx_fill_window(w->parent, g.r, g.n, w->border_pixel, NULL, 0, 0);
  }
  __bx_region_free(&g);
}

static void send_expose(bx_window *w, const bx_region *g) {
  if (!(window_masks(w) & BX_ExposureMask))
    return;
  unsigned char ev[32];
  for (int i = 0; i < g->n; i++) {
    memset(ev, 0, sizeof ev);
    ev[0] = BX_Expose;
    bx_put32le(ev + 4, w->d.r.id);
    ev[8] = (unsigned char)g->r[i].x1;
    ev[9] = (unsigned char)(g->r[i].x1 >> 8);
    ev[10] = (unsigned char)g->r[i].y1;
    ev[11] = (unsigned char)(g->r[i].y1 >> 8);
    int ww = g->r[i].x2 - g->r[i].x1, hh = g->r[i].y2 - g->r[i].y1, cnt = g->n - 1 - i;
    ev[12] = (unsigned char)ww;
    ev[13] = (unsigned char)(ww >> 8);
    ev[14] = (unsigned char)hh;
    ev[15] = (unsigned char)(hh >> 8);
    ev[16] = (unsigned char)cnt;
    ev[17] = (unsigned char)(cnt >> 8);
    __bx_deliver(w, BX_ExposureMask, ev, NULL);
  }
}

/* ---- exposure by before/after snapshots ----
 *
 * A change to the tree (map, unmap, configure, restack, circulate) is
 * bracketed by snap_begin/snap_end over the subtree it can affect. Before,
 * every InputOutput window's visible region (inferiors excluded) is recorded
 * in backing-store coordinates; after, a window keeps the part of its old
 * region that is still visible (moved along with the window, its contents
 * copied in the backing store, and shifted by bit gravity for the resized
 * window); the rest of its new visible region is painted with the
 * background and reported in Expose events. Windows are visited parent
 * first, children from the top of the stack down. Borders are repainted. */

typedef struct snapent {
  bx_window *w;
  bx_region old;
  int ox, oy;
} snapent;

typedef struct snap {
  snapent *e;
  int n, cap;
  bx_window *top;
} snap;

static snap *active_snap;
static void gravity_offset(int g, int dw, int dh, int *dx, int *dy);

static void snap_collect(snap *s, bx_window *w) {
  if (w->cls != 1)
    return;
  if (s->n == s->cap) {
    int nc = s->cap ? s->cap * 2 : 16;
    snapent *ne = realloc(s->e, sizeof *ne * (size_t)nc);
    if (!ne)
      return;
    s->e = ne;
    s->cap = nc;
  }
  snapent *e = &s->e[s->n++];
  e->w = w;
  __bx_host_offset(w, &e->ox, &e->oy);
  if (__bx_visible_region(w, 0, &e->old) < 0)
    __bx_region_init(&e->old);
  __bx_region_translate(&e->old, e->ox, e->oy);
  for (bx_window *c = w->last; c; c = c->prev)
    snap_collect(s, c);
}

/* sub: the subtree the change can affect (a top-level or a window inside
 * one). NULL when nothing is to be done or a snapshot is already open (the
 * open one covers the nested change). */
static snap *snap_begin(bx_window *sub) {
  if (!sub || sub == root || active_snap)
    return NULL;
  snap *s = calloc(1, sizeof *s);
  if (!s)
    return NULL;
  s->top = __bx_toplevel(sub);
  snap_collect(s, sub);
  active_snap = s;
  return s;
}

/* a window in an open snapshot is going away */
static void snap_forget(bx_window *w) {
  if (!active_snap)
    return;
  for (int i = 0; i < active_snap->n; i++)
    if (active_snap->e[i].w == w)
      active_snap->e[i].w = NULL;
}

static void region_subtract_region(bx_region *g, const bx_region *h) {
  for (int i = 0; i < h->n && g->n; i++)
    __bx_region_subtract(g, &h->r[i]);
}

/* resized: the window whose size changed (or NULL), with its old size */
static void snap_end(snap *s, bx_window *resized, int oldw, int oldh) {
  if (!s)
    return;
  active_snap = NULL;
  bx_host *h = s->top && !s->top->destroyed ? s->top->host : NULL;
  bx_region *exposed = calloc((size_t)(s->n ? s->n : 1), sizeof *exposed);
  bx_region *keep = calloc((size_t)(s->n ? s->n : 1), sizeof *keep);
  int *ddx = calloc((size_t)(s->n ? s->n : 1), sizeof *ddx), *ddy = calloc((size_t)(s->n ? s->n : 1), sizeof *ddy);
  int ncopy = 0;
  if (!exposed || !keep || !ddx || !ddy) {
    free(exposed);
    free(keep);
    free(ddx);
    free(ddy);
    for (int i = 0; i < s->n; i++)
      __bx_region_free(&s->e[i].old);
    free(s->e);
    free(s);
    return;
  }
  for (int i = 0; i < s->n; i++) {
    snapent *e = &s->e[i];
    __bx_region_init(&exposed[i]);
    __bx_region_init(&keep[i]);
    bx_window *w = e->w;
    if (!w || w->destroyed)
      continue;
    int nx, ny;
    __bx_host_offset(w, &nx, &ny);
    bx_region nw;
    if (__bx_visible_region(w, 0, &nw) < 0)
      continue;
    __bx_region_translate(&nw, nx, ny);
    int dx = nx - e->ox, dy = ny - e->oy, forget = 0;
    if (w == resized) {
      int gx = 0, gy = 0;
      if (w->bit_gravity == 0)
        forget = 1;
      else if (w->bit_gravity == 10) {
        gx = e->ox - nx;   /* Static: the contents stay where they are */
        gy = e->oy - ny;
      } else {
        gravity_offset(w->bit_gravity, w->d.width - oldw, w->d.height - oldh, &gx, &gy);
      }
      dx += gx;
      dy += gy;
    }
    if (!forget && e->old.n) {
      for (int k = 0; k < e->old.n; k++)
        __bx_region_add(&keep[i], &e->old.r[k]);
      __bx_region_translate(&keep[i], dx, dy);
      __bx_region_intersect_region(&keep[i], &nw);
    }
    ddx[i] = dx;
    ddy[i] = dy;
    if (keep[i].n && (dx || dy))
      ncopy++;
    exposed[i] = nw;
    region_subtract_region(&exposed[i], &keep[i]);
    __bx_region_canon(&exposed[i]);
  }
  /* move the kept contents of moved windows, all reading the old pixels */
  if (ncopy && h && h->px) {
    size_t npx = (size_t)h->pw * h->ph;
    uint32_t *old = malloc(npx * 4);
    if (old) {
      memcpy(old, h->px, npx * 4);
      for (int i = 0; i < s->n; i++) {
        if (!keep[i].n || !(ddx[i] || ddy[i]))
          continue;
        for (int k = 0; k < keep[i].n; k++) {
          bx_rect r = keep[i].r[k];
          if (r.x1 < 0) r.x1 = 0;
          if (r.y1 < 0) r.y1 = 0;
          if (r.x2 > h->pw) r.x2 = h->pw;
          if (r.y2 > h->ph) r.y2 = h->ph;
          for (int y = r.y1; y < r.y2; y++) {
            int sy = y - ddy[i], sx = r.x1 - ddx[i];
            int x1 = r.x1, x2 = r.x2;
            if (sy < 0 || sy >= h->ph)
              continue;
            if (sx < 0) {
              x1 -= sx;
              sx = 0;
            }
            if (sx + (x2 - x1) > h->pw)
              x2 = x1 + (h->pw - sx);
            if (x2 > x1)
              memcpy(h->px + (size_t)y * h->pw + x1, old + (size_t)sy * h->pw + sx, (size_t)(x2 - x1) * 4);
          }
          __bx_host_damage(h, r.x1, r.y1, r.x2, r.y2);
        }
      }
      free(old);
    }
  }
  /* backgrounds and Expose events, parent first */
  for (int i = 0; i < s->n; i++) {
    bx_window *w = s->e[i].w;
    if (w && !w->destroyed && exposed[i].n) {
      int nx, ny;
      __bx_host_offset(w, &nx, &ny);
      __bx_region_translate(&exposed[i], -nx, -ny);
      for (int k = 0; k < exposed[i].n; k++)
        __bx_paint_background(w, &exposed[i].r[k]);
      send_expose(w, &exposed[i]);
    }
  }
  for (int i = 0; i < s->n; i++)
    if (s->e[i].w && !s->e[i].w->destroyed)
      paint_border(s->e[i].w);
  for (int i = 0; i < s->n; i++) {
    __bx_region_free(&exposed[i]);
    __bx_region_free(&keep[i]);
    __bx_region_free(&s->e[i].old);
  }
  free(exposed);
  free(keep);
  free(ddx);
  free(ddy);
  free(s->e);
  free(s);
}

/* Exposes area `a` (in w's coordinates, NULL = all) of w: background and
 * Expose for w's visible part, then recursively for viewable children. */
static void expose_tree(bx_window *w, const bx_rect *a) {
  if (!w->mapped || w->cls != 1)
    return;
  bx_region g;
  if (__bx_visible_region(w, 0, &g) < 0)
    return;
  if (a)
    __bx_region_intersect(&g, a);
  __bx_region_canon(&g);
  for (int i = 0; i < g.n; i++)
    __bx_paint_background(w, &g.r[i]);
  paint_border(w);
  send_expose(w, &g);
  __bx_region_free(&g);
  for (bx_window *c = w->first; c; c = c->next) {
    if (!c->mapped)
      continue;
    if (a) {
      int cx = c->x + c->bw, cy = c->y + c->bw;
      bx_rect ca = {a->x1 - cx, a->y1 - cy, a->x2 - cx, a->y2 - cy};
      bx_rect o = {-c->bw, -c->bw, c->d.width + c->bw, c->d.height + c->bw};
      if (ca.x2 <= o.x1 || ca.x1 >= o.x2 || ca.y2 <= o.y1 || ca.y1 >= o.y2)
        continue;
      expose_tree(c, &ca);
    } else {
      expose_tree(c, NULL);
    }
  }
}

void __bx_expose(bx_window *w, const bx_rect *r, int n) {
  if (!r) {
    expose_tree(w, NULL);
    return;
  }
  for (int i = 0; i < n; i++)
    expose_tree(w, &r[i]);
}

/* ---- pointer state helpers ---- */

static uint32_t key_state(void) {
  uint32_t s = 0;
  if (GetKeyState(VK_SHIFT) < 0)
    s |= BX_ShiftMask;
  if (GetKeyState(VK_CAPITAL) & 1)
    s |= BX_LockMask;
  int altgr = GetKeyState(VK_RMENU) < 0 && GetKeyState(VK_LCONTROL) < 0;
  if (GetKeyState(VK_CONTROL) < 0 && !altgr)
    s |= BX_ControlMask;
  if (GetKeyState(VK_LMENU) < 0 || (GetKeyState(VK_RMENU) < 0 && !altgr))
    s |= BX_Mod1Mask;
  if (GetKeyState(VK_NUMLOCK) & 1)
    s |= BX_Mod2Mask;
  if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0)
    s |= BX_Mod4Mask;
  if (altgr)
    s |= BX_Mod5Mask;
  return s | __bx.buttons;
}

uint32_t __bx_key_state(void) { return key_state(); }

static void pointer_root_pos(int *x, int *y) {
  POINT p;
  if (GetCursorPos(&p)) {
    __bx.ptr_x = p.x - __bx.vx;
    __bx.ptr_y = p.y - __bx.vy;
  }
  *x = __bx.ptr_x;
  *y = __bx.ptr_y;
}

/* deepest viewable window of the subtree of w containing root point (x,y) */
static bx_window *window_at(bx_window *w, int x, int y) {
  int ox, oy;
  __bx_abs_origin(w, &ox, &oy);
  for (bx_window *c = w->last; c; c = c->prev) {
    if (!c->mapped)
      continue;
    if (w == root && !c->host)
      continue;
    int cx = ox + c->x, cy = oy + c->y;
    if (x >= cx && y >= cy && x < cx + c->d.width + 2 * c->bw && y < cy + c->d.height + 2 * c->bw &&
        __bx_shape_contains(c, BX_SHAPE_BOUNDING, x - cx - c->bw, y - cy - c->bw) &&
        __bx_shape_contains(c, BX_SHAPE_INPUT, x - cx - c->bw, y - cy - c->bw))
      return window_at(c, x, y);
  }
  return w;
}

/* the child of `anc` on the way to `w` (NULL if w == anc or not below) */
static bx_window *child_toward(bx_window *anc, bx_window *w) {
  for (; w && w->parent; w = w->parent)
    if (w->parent == anc)
      return w;
  return NULL;
}

/* ---- window creation ---- */

typedef struct attrs {
  uint32_t mask;
  uint8_t bg_mode, border_mode, bit_gravity, win_gravity, backing_store, override_redirect, save_under;
  uint32_t bg_pixel, border_pixel;
  bx_pixmap *bg_pixmap, *border_pixmap;
  uint32_t backing_planes, backing_pixel, event_mask, dont_propagate, colormap;
  bx_cursor *cursor;
  int cursor_set;
} attrs;

static int popcount(uint32_t m) {
  int n = 0;
  for (; m; m &= m - 1)
    n++;
  return n;
}

/* parses and checks a value list for window w (being created when `creating`) */
static int parse_attrs(bx_req *r, bx_window *w, int creating, uint32_t mask, const unsigned char *v, attrs *a,
                       uint32_t *bad) {
  memset(a, 0, sizeof *a);
  a->mask = mask;
  if (mask & ~0x7fffu) {
    *bad = mask;
    return BX_BadValue;
  }
  for (int bit = 0; bit < 15; bit++) {
    if (!(mask & (1u << bit)))
      continue;
    uint32_t val = bx_rd32(r->c, v);
    v += 4;
    if (w->cls == 2 && bit != 5 && bit != 9 && bit != 11 && bit != 12 && bit != 14)
      return BX_BadMatch;
    switch (bit) {
    case 0:   /* background-pixmap */
      if (val == 0) {
        a->bg_mode = 0;
      } else if (val == 1) {
        if (!w->parent || w->parent->d.depth != w->d.depth)
          return BX_BadMatch;
        a->bg_mode = 3;
      } else {
        bx_pixmap *p = __bx_lookup(val, BX_RES_PIXMAP);
        if (!p) {
          *bad = val;
          return BX_BadPixmap;
        }
        if (p->d.depth != w->d.depth)
          return BX_BadMatch;
        a->bg_mode = 2;
        a->bg_pixmap = p;
      }
      break;
    case 1:
      a->bg_pixel = val;
      break;
    case 2:   /* border-pixmap */
      if (val == 0) {
        if (!w->parent || w->parent->d.depth != w->d.depth)
          return BX_BadMatch;
        a->border_mode = 0;
      } else {
        bx_pixmap *p = __bx_lookup(val, BX_RES_PIXMAP);
        if (!p) {
          *bad = val;
          return BX_BadPixmap;
        }
        if (p->d.depth != w->d.depth)
          return BX_BadMatch;
        a->border_mode = 2;
        a->border_pixmap = p;
      }
      break;
    case 3:
      a->border_pixel = val;
      break;
    case 4:
      if (val > 10) {
        *bad = val;
        return BX_BadValue;
      }
      a->bit_gravity = (uint8_t)val;
      break;
    case 5:
      if (val > 10) {
        *bad = val;
        return BX_BadValue;
      }
      a->win_gravity = (uint8_t)val;
      break;
    case 6:
      if (val > 2) {
        *bad = val;
        return BX_BadValue;
      }
      a->backing_store = (uint8_t)val;
      break;
    case 7:
      a->backing_planes = val;
      break;
    case 8:
      a->backing_pixel = val;
      break;
    case 9:
      if (val > 1) {
        *bad = val;
        return BX_BadValue;
      }
      a->override_redirect = (uint8_t)val;
      break;
    case 10:
      if (val > 1) {
        *bad = val;
        return BX_BadValue;
      }
      a->save_under = (uint8_t)val;
      break;
    case 11:
      if (val & ~BX_AllEventMask) {
        *bad = val;
        return BX_BadValue;
      }
      a->event_mask = val;
      {
        /* only one client may select these on a window */
        uint32_t excl = val & (BX_SubstructureRedirectMask | BX_ResizeRedirectMask | BX_ButtonPressMask);
        if (excl)
          for (bx_evsel *s = w->sel; s; s = s->next)
            if (s->c != r->c && (s->mask & excl))
              return BX_BadAccess;
      }
      break;
    case 12:
      if (val & ~BX_DeviceEventMask) {
        *bad = val;
        return BX_BadValue;
      }
      a->dont_propagate = val;
      break;
    case 13:
      if (val == 0) {
        if (!w->parent || w->parent->visual != w->visual)
          return BX_BadMatch;
        a->colormap = w->parent->colormap;
      } else {
        bx_colormap *m = __bx_lookup(val, BX_RES_COLORMAP);
        if (!m && val != __bx.default_cmap) {
          *bad = val;
          return BX_BadColor;
        }
        uint32_t mv = m ? m->visual : __bx.root_visual;
        if (mv != w->visual)
          return BX_BadMatch;
        a->colormap = val;
      }
      break;
    case 14:
      if (val) {
        a->cursor = __bx_lookup(val, BX_RES_CURSOR);
        if (!a->cursor) {
          *bad = val;
          return BX_BadCursor;
        }
      }
      a->cursor_set = 1;
      break;
    }
  }
  (void)creating;
  return 0;
}

static void apply_attrs(bx_req *r, bx_window *w, const attrs *a) {
  uint32_t m = a->mask;
  if (m & 1) {
    if (w->bg_pixmap)
      __bx_pixmap_unref(w->bg_pixmap);
    w->bg_pixmap = NULL;
    w->bg_mode = a->bg_mode;
    if (a->bg_mode == 2) {
      w->bg_pixmap = a->bg_pixmap;
      a->bg_pixmap->refs++;
    }
  }
  if (m & 2) {
    if (w->bg_pixmap)
      __bx_pixmap_unref(w->bg_pixmap);
    w->bg_pixmap = NULL;
    w->bg_mode = 1;
    w->bg_pixel = a->bg_pixel;
  }
  if (m & 4) {
    if (w->border_pixmap)
      __bx_pixmap_unref(w->border_pixmap);
    w->border_pixmap = NULL;
    if (a->border_mode == 0) {
      /* CopyFromParent: a copy of the parent's border */
      w->border_mode = w->parent->border_mode == 2 ? 2 : 1;
      w->border_pixel = w->parent->border_pixel;
      if (w->parent->border_pixmap) {
        w->border_pixmap = w->parent->border_pixmap;
        w->border_pixmap->refs++;
      }
    } else {
      w->border_mode = 2;
      w->border_pixmap = a->border_pixmap;
      a->border_pixmap->refs++;
    }
  }
  if (m & 8) {
    if (w->border_pixmap)
      __bx_pixmap_unref(w->border_pixmap);
    w->border_pixmap = NULL;
    w->border_mode = 1;
    w->border_pixel = a->border_pixel;
  }
  if (m & 0x10)
    w->bit_gravity = a->bit_gravity;
  if (m & 0x20)
    w->win_gravity = a->win_gravity;
  if (m & 0x40)
    w->backing_store = a->backing_store;
  if (m & 0x80)
    w->backing_planes = a->backing_planes;
  if (m & 0x100)
    w->backing_pixel = a->backing_pixel;
  if (m & 0x200)
    w->override_redirect = a->override_redirect;
  if (m & 0x400)
    w->save_under = a->save_under;
  if (m & 0x800) {
    bx_evsel *s = sel_of(w, r->c);
    if (a->event_mask) {
      if (!s) {
        s = calloc(1, sizeof *s);
        if (s) {
          s->c = r->c;
          s->next = w->sel;
          w->sel = s;
        }
      }
      if (s)
        s->mask = a->event_mask;
    } else if (s) {
      for (bx_evsel **pp = &w->sel; *pp; pp = &(*pp)->next)
        if (*pp == s) {
          *pp = s->next;
          free(s);
          break;
        }
    }
  }
  if (m & 0x1000)
    w->dont_propagate = a->dont_propagate;
  if (m & 0x2000)
    w->colormap = a->colormap;
  if (m & 0x4000) {
    if (w->cursor)
      __bx_cursor_unref(w->cursor);
    w->cursor = a->cursor;
    if (w->cursor)
      w->cursor->refs++;
    if (__bx.pointer_win && (__bx.pointer_win == w || is_inferior(__bx.pointer_win, w)))
      __bx_host_cursor(__bx.pointer_win);
  }
}

int __bx_CreateWindow(bx_req *r, uint32_t *bad) {
  if (r->len < 32)
    return BX_BadLength;
  uint32_t wid = R32(r, 4), pid = R32(r, 8), mask = R32(r, 28);
  if (r->len != 32 + 4 * (size_t)popcount(mask & 0x7fff) || (mask & ~0x7fffu)) {
    if (mask & ~0x7fffu) {
      *bad = mask;
      return BX_BadValue;
    }
    return BX_BadLength;
  }
  if (!__bx_id_ok(r->c, wid)) {
    *bad = wid;
    return BX_BadIDChoice;
  }
  bx_window *p = __bx_window_get(r, pid);
  if (!p) {
    *bad = pid;
    return BX_BadWindow;
  }
  int depth = R8(r, 1);
  int x = (int16_t)R16(r, 12), y = (int16_t)R16(r, 14);
  int w = R16(r, 16), h = R16(r, 18), bw = R16(r, 20);
  int cls = R16(r, 22);
  uint32_t vis = R32(r, 24);
  if (w == 0 || h == 0) {
    *bad = 0;
    return BX_BadValue;
  }
  if (cls > 2) {
    *bad = (uint32_t)cls;
    return BX_BadValue;
  }
  if (cls == 0)
    cls = p->cls;
  if (cls == 1) {
    if (p->cls == 2)
      return BX_BadMatch;
    if (depth == 0)
      depth = p->d.depth;
    if (vis == 0)
      vis = p->visual;
    if (!((depth == 24 && vis == ROOT_VISUAL) || (depth == 32 && vis == ARGB_VISUAL)))
      return BX_BadMatch;
  } else {
    if (bw != 0 || depth != 0)
      return BX_BadMatch;
    if (vis == 0)
      vis = p->visual;
    if (vis != ROOT_VISUAL && vis != ARGB_VISUAL)
      return BX_BadMatch;
    depth = 0;
  }
  bx_window *nw = calloc(1, sizeof *nw);
  if (!nw)
    return BX_BadAlloc;
  nw->d.r.id = wid;
  nw->d.r.type = BX_RES_WINDOW;
  nw->d.r.owner = r->c;
  nw->d.depth = (uint8_t)depth;
  nw->d.is_window = 1;
  nw->d.width = w;
  nw->d.height = h;
  nw->x = x;
  nw->y = y;
  nw->bw = bw;
  nw->cls = (uint16_t)cls;
  nw->visual = vis;
  nw->parent = p;
  nw->win_gravity = 1;
  nw->backing_planes = 0xffffffffu;
  nw->colormap = vis == p->visual ? p->colormap : 0;
  nw->bg_mode = 0;
  /* border: CopyFromParent unless given */
  nw->border_mode = p->border_mode == 2 ? 2 : 1;
  nw->border_pixel = p->border_pixel;
  if (cls == 1 && !(mask & 0xc) && depth != p->d.depth) {
    free(nw);
    return BX_BadMatch;
  }
  if (cls == 1 && !(mask & 0x2000) && vis != p->visual) {
    free(nw);
    return BX_BadMatch;
  }
  attrs a;
  int err = parse_attrs(r, nw, 1, mask, r->p + 32, &a, bad);
  if (err) {
    free(nw);
    return err;
  }
  if (p->border_pixmap && nw->border_mode == 2 && !(mask & 0xc)) {
    nw->border_pixmap = p->border_pixmap;
    nw->border_pixmap->refs++;
  }
  if (__bx_add(&nw->d.r) < 0) {
    free(nw);
    return BX_BadAlloc;
  }
  /* on top of the parent's children */
  nw->prev = p->last;
  if (p->last)
    p->last->next = nw;
  else
    p->first = nw;
  p->last = nw;
  apply_attrs(r, nw, &a);
  if (p == root && cls == 1 && __bx_host_create(nw) < 0) {
    __bx_window_destroy(nw, 0);
    return BX_BadAlloc;
  }
  if (p == root && cls == 2)
    __bx_host_create(nw);   /* InputOnly top-levels get no surface; failure is harmless */
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_CreateNotify;
  bx_put32le(ev + 4, p->d.r.id);
  bx_put32le(ev + 8, wid);
  ev[12] = (unsigned char)x;
  ev[13] = (unsigned char)(x >> 8);
  ev[14] = (unsigned char)y;
  ev[15] = (unsigned char)(y >> 8);
  ev[16] = (unsigned char)w;
  ev[17] = (unsigned char)(w >> 8);
  ev[18] = (unsigned char)h;
  ev[19] = (unsigned char)(h >> 8);
  ev[20] = (unsigned char)bw;
  ev[21] = (unsigned char)(bw >> 8);
  ev[22] = nw->override_redirect;
  __bx_deliver(p, BX_SubstructureNotifyMask, ev, NULL);
  return 0;
}

int __bx_ChangeWindowAttributes(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t wid = R32(r, 4), mask = R32(r, 8);
  if (mask & ~0x7fffu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (r->len != 12 + 4 * (size_t)popcount(mask))
    return BX_BadLength;
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  attrs a;
  int err = parse_attrs(r, w, 0, mask, r->p + 12, &a, bad);
  if (err)
    return err;
  apply_attrs(r, w, &a);
  return 0;
}

int __bx_GetWindowAttributes(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  unsigned char *p = __bx_reply(r->c, 12);
  if (!p)
    return 0;
  bx_client *c = r->c;
  bx_evsel *s = sel_of(w, c);
  p[1] = w->backing_store;
  bx_wr32(c, p + 8, w->visual);
  bx_wr16(c, p + 12, w->cls);
  p[14] = w->bit_gravity;
  p[15] = w->win_gravity;
  bx_wr32(c, p + 16, w->backing_planes);
  bx_wr32(c, p + 20, w->backing_pixel);
  p[24] = w->save_under;
  p[25] = 1;   /* map is installed */
  p[26] = (unsigned char)(!w->mapped ? 0 : __bx_viewable(w) ? 2 : 1);
  p[27] = w->override_redirect;
  bx_wr32(c, p + 28, w->colormap);
  bx_wr32(c, p + 32, window_masks(w));
  bx_wr32(c, p + 36, s ? s->mask : 0);
  bx_wr16(c, p + 40, w->dont_propagate);
  return 0;
}

/* ---- destruction ---- */

static void unmap_window(bx_window *w, int from_configure, int send);
static void focus_window_gone(bx_window *w);
static void grabs_window_gone(bx_window *w);

static void destroy_rec(bx_window *w, int send_events) {
  while (w->last)
    destroy_rec(w->last, send_events);
  if (send_events) {
    unsigned char ev[32];
    memset(ev, 0, sizeof ev);
    ev[0] = BX_DestroyNotify;
    bx_put32le(ev + 8, w->d.r.id);
    __bx_structure_event(w, ev);
  }
  /* unlink */
  bx_window *p = w->parent;
  if (p) {
    if (w->prev)
      w->prev->next = w->next;
    else
      p->first = w->next;
    if (w->next)
      w->next->prev = w->prev;
    else
      p->last = w->prev;
  }
  w->destroyed = 1;
  snap_forget(w);
  __bx_selection_window_gone(w);
  __bx_ext_window_gone(w);
  focus_window_gone(w);
  grabs_window_gone(w);
  if (__bx.pointer_win == w)
    __bx.pointer_win = p ? p : root;
  if (w->host)
    __bx_host_destroy(w);
  __bx_props_free(w);
  while (w->sel) {
    bx_evsel *s = w->sel;
    w->sel = s->next;
    free(s);
  }
  if (w->bg_pixmap)
    __bx_pixmap_unref(w->bg_pixmap);
  if (w->border_pixmap)
    __bx_pixmap_unref(w->border_pixmap);
  if (w->cursor)
    __bx_cursor_unref(w->cursor);
  __bx_remove(w->d.r.id);
  free(w);
}

void __bx_window_destroy(bx_window *w, int send_events) {
  if (!w || w == root)
    return;
  if (w->mapped)
    unmap_window(w, 0, send_events);   /* the exposures happen here */
  destroy_rec(w, send_events);
}

int __bx_DestroyWindow(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  __bx_window_destroy(w, 1);
  return 0;
}

int __bx_DestroySubwindows(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  while (w->first)
    __bx_window_destroy(w->first, 1);
  return 0;
}

int __bx_ChangeSaveSet(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (R8(r, 1) > 1) {
    *bad = R8(r, 1);
    return BX_BadValue;
  }
  if (w->d.r.owner == r->c)
    return BX_BadMatch;
  return 0;   /* BX does not reparent, so the save-set has nothing to restore */
}

/* ---- mapping ---- */

static void map_window(bx_window *w) {
  if (w->mapped)
    return;
  snap *sn = __bx_viewable(w->parent) ? snap_begin(w->parent == root ? w : w->parent) : NULL;
  w->mapped = 1;
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_MapNotify;
  bx_put32le(ev + 8, w->d.r.id);
  ev[12] = w->override_redirect;
  __bx_structure_event(w, ev);
  if (w->parent == root && w->host && __bx_viewable(w))
    __bx_host_map(w, 1);
  snap_end(sn, NULL, 0, 0);
}

static void unmap_window(bx_window *w, int from_configure, int send) {
  if (!w->mapped)
    return;
  int was_viewable = __bx_viewable(w);
  snap *sn = was_viewable && w->parent != root ? snap_begin(w->parent) : NULL;
  w->mapped = 0;
  if (send) {
    unsigned char ev[32];
    memset(ev, 0, sizeof ev);
    ev[0] = BX_UnmapNotify;
    bx_put32le(ev + 8, w->d.r.id);
    ev[12] = (unsigned char)from_configure;
    __bx_structure_event(w, ev);
  }
  snap_end(sn, NULL, 0, 0);
  if (!was_viewable)
    return;
  if (w->parent == root && w->host)
    __bx_host_map(w, 0);
  if (__bx.pointer_win && (__bx.pointer_win == w || is_inferior(__bx.pointer_win, w)))
    __bx.pointer_win = w->parent;
  /* a focus window that became unviewable reverts */
  if (__bx.focus > 1) {
    bx_window *f = __bx_lookup(__bx.focus, BX_RES_WINDOW);
    if (f && (f == w || is_inferior(f, w)))
      focus_window_gone(f);
  }
}

int __bx_MapWindow(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (w->mapped) {
    __bx_wm_remap(w);   /* minimized: comes back */
    return 0;
  }
  bx_client *rd = w->override_redirect ? NULL : redirector(w->parent, r->c, BX_SubstructureRedirectMask);
  if (rd) {
    unsigned char ev[32];
    memset(ev, 0, sizeof ev);
    ev[0] = BX_MapRequest;
    bx_put32le(ev + 4, w->parent->d.r.id);
    bx_put32le(ev + 8, w->d.r.id);
    __bx_event(rd, ev);
    return 0;
  }
  map_window(w);
  return 0;
}

int __bx_MapSubwindows(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  /* top to bottom */
  bx_window **list = NULL;
  int n = 0;
  for (bx_window *c = w->last; c; c = c->prev)
    n++;
  list = malloc(sizeof *list * (size_t)(n ? n : 1));
  if (!list)
    return BX_BadAlloc;
  n = 0;
  for (bx_window *c = w->last; c; c = c->prev)
    list[n++] = c;
  snap *sn = w != root && __bx_viewable(w) ? snap_begin(w) : NULL;
  for (int i = 0; i < n; i++) {
    bx_window *c = list[i];
    if (c->mapped)
      continue;
    bx_client *rd = c->override_redirect ? NULL : redirector(w, r->c, BX_SubstructureRedirectMask);
    if (rd) {
      unsigned char ev[32];
      memset(ev, 0, sizeof ev);
      ev[0] = BX_MapRequest;
      bx_put32le(ev + 4, w->d.r.id);
      bx_put32le(ev + 8, c->d.r.id);
      __bx_event(rd, ev);
    } else {
      map_window(c);
    }
  }
  snap_end(sn, NULL, 0, 0);
  free(list);
  return 0;
}

int __bx_UnmapWindow(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (w != root)
    unmap_window(w, 0, 1);
  return 0;
}

int __bx_UnmapSubwindows(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  snap *sn = w != root && __bx_viewable(w) ? snap_begin(w) : NULL;
  for (bx_window *c = w->first; c; c = c->next)
    unmap_window(c, 0, 1);
  snap_end(sn, NULL, 0, 0);
  return 0;
}

/* ---- configuration ---- */

static void unlink_sibling(bx_window *w) {
  bx_window *p = w->parent;
  if (w->prev)
    w->prev->next = w->next;
  else
    p->first = w->next;
  if (w->next)
    w->next->prev = w->prev;
  else
    p->last = w->prev;
  w->prev = w->next = NULL;
}

/* puts w directly above `below` (NULL: at the bottom) */
static void link_above(bx_window *w, bx_window *below) {
  bx_window *p = w->parent;
  w->prev = below;
  w->next = below ? below->next : p->first;
  if (w->prev)
    w->prev->next = w;
  else
    p->first = w;
  if (w->next)
    w->next->prev = w;
  else
    p->last = w;
}

static int overlaps(bx_window *a, bx_window *b) {
  bx_rect x = outer_rect(a), y = outer_rect(b);
  return x.x1 < y.x2 && y.x1 < x.x2 && x.y1 < y.y2 && y.y1 < x.y2;
}

/* applies a stack mode; returns 1 if the order changed */
static int restack(bx_window *w, bx_window *sib, int mode) {
  bx_window *oldprev = w->prev;
  switch (mode) {
  case 0:   /* Above */
    unlink_sibling(w);
    link_above(w, sib ? sib : w->parent->last);
    break;
  case 1:   /* Below */
    unlink_sibling(w);
    link_above(w, sib ? sib->prev : NULL);
    break;
  case 2: {   /* TopIf: raise if a sibling (or sib) occludes w */
    int occl = 0;
    for (bx_window *s = w->next; s; s = s->next)
      if (s->mapped && (!sib || s == sib) && overlaps(s, w))
        occl = 1;
    if (occl) {
      unlink_sibling(w);
      link_above(w, w->parent->last);
    }
    break;
  }
  case 3: {   /* BottomIf: lower if w occludes a sibling (or sib) */
    int occl = 0;
    for (bx_window *s = w->prev; s; s = s->prev)
      if (s->mapped && (!sib || s == sib) && overlaps(s, w))
        occl = 1;
    if (occl) {
      unlink_sibling(w);
      link_above(w, NULL);
    }
    break;
  }
  case 4: {   /* Opposite */
    int above = 0, below = 0;
    for (bx_window *s = w->next; s; s = s->next)
      if (s->mapped && (!sib || s == sib) && overlaps(s, w))
        above = 1;
    for (bx_window *s = w->prev; s; s = s->prev)
      if (s->mapped && (!sib || s == sib) && overlaps(s, w))
        below = 1;
    unlink_sibling(w);
    if (above)
      link_above(w, w->parent->last);
    else if (below)
      link_above(w, NULL);
    else
      link_above(w, oldprev);
    break;
  }
  }
  return w->prev != oldprev;
}

static void configure_notify(bx_window *w) {
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_ConfigureNotify;
  bx_put32le(ev + 8, w->d.r.id);
  bx_put32le(ev + 12, w->prev ? w->prev->d.r.id : 0);
  ev[16] = (unsigned char)w->x;
  ev[17] = (unsigned char)(w->x >> 8);
  ev[18] = (unsigned char)w->y;
  ev[19] = (unsigned char)(w->y >> 8);
  ev[20] = (unsigned char)w->d.width;
  ev[21] = (unsigned char)(w->d.width >> 8);
  ev[22] = (unsigned char)w->d.height;
  ev[23] = (unsigned char)(w->d.height >> 8);
  ev[24] = (unsigned char)w->bw;
  ev[25] = (unsigned char)(w->bw >> 8);
  ev[26] = w->override_redirect;
  __bx_structure_event(w, ev);
}

/* offset of a gravity point for a size change dw, dh */
static void gravity_offset(int g, int dw, int dh, int *dx, int *dy) {
  static const int fx[11] = {0, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0};   /* x: 0 west 1 centre 2 east */
  static const int fy[11] = {0, 0, 0, 0, 1, 1, 1, 2, 2, 2, 0};
  if (g > 10 || g == 10) {
    *dx = *dy = 0;
    return;
  }
  *dx = fx[g] == 0 ? 0 : fx[g] == 1 ? dw / 2 : dw;
  *dy = fy[g] == 0 ? 0 : fy[g] == 1 ? dh / 2 : dh;
}

/* children follow their win-gravity when w changes size */
static void children_gravity(bx_window *w, int dw, int dh) {
  for (bx_window *c = w->first; c; c = c->next) {
    if (c->win_gravity == 1)
      continue;
    if (c->win_gravity == 0) {   /* Unmap */
      unmap_window(c, 1, 1);
      continue;
    }
    int dx, dy;
    gravity_offset(c->win_gravity, dw, dh, &dx, &dy);
    if (!dx && !dy)
      continue;
    c->x += dx;
    c->y += dy;
    unsigned char ev[32];
    memset(ev, 0, sizeof ev);
    ev[0] = BX_GravityNotify;
    bx_put32le(ev + 8, c->d.r.id);
    ev[12] = (unsigned char)c->x;
    ev[13] = (unsigned char)(c->x >> 8);
    ev[14] = (unsigned char)c->y;
    ev[15] = (unsigned char)(c->y >> 8);
    __bx_structure_event(c, ev);
  }
}

/* moves/resizes w (all values final); from_host: Windows did it */
static snap *configure_snap(bx_window *w) {
  if (!__bx_viewable(w))
    return NULL;
  return snap_begin(w->parent == root ? w : w->parent);
}

void *__bx_tree_change_begin(bx_window *w) { return w == root ? NULL : configure_snap(w); }
void __bx_tree_change_end(void *s) { snap_end(s, NULL, 0, 0); }

static void do_configure(bx_window *w, int x, int y, int ww, int hh, int bw, int restacked, int from_host, snap *sn) {
  int moved = x != w->x || y != w->y || bw != w->bw;
  int resized = ww != w->d.width || hh != w->d.height;
  int oldw = w->d.width, oldh = w->d.height;
  if (!sn && (moved || resized))
    sn = configure_snap(w);
  w->x = x;
  w->y = y;
  w->bw = bw;
  w->d.width = ww;
  w->d.height = hh;
  if (resized)
    children_gravity(w, ww - oldw, hh - oldh);
  configure_notify(w);
  int view = w->mapped && __bx_viewable(w);
  if (w->parent == root) {
    if (resized && w->host)
      __bx_host_resize(w);
    if (!from_host && (moved || resized) && w->host)
      __bx_host_configure(w);
    if (restacked && w->host && view) {
      __bx_host_raise(w, w->next == NULL);
      if (w->host->wm.managed)
        __bx_wm_client_list();
    }
  }
  snap_end(sn, resized ? w : NULL, oldw, oldh);
}

int __bx_ConfigureWindow(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  uint32_t mask = R16(r, 8);
  if (mask & ~0x7fu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (r->len != 12 + 4 * (size_t)popcount(mask))
    return BX_BadLength;
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  int x = w->x, y = w->y, ww = w->d.width, hh = w->d.height, bw = w->bw, mode = -1;
  bx_window *sib = NULL;
  uint32_t sibid = 0;
  const unsigned char *v = r->p + 12;
  for (int bit = 0; bit < 7; bit++) {
    if (!(mask & (1u << bit)))
      continue;
    uint32_t val = bx_rd32(r->c, v);
    v += 4;
    switch (bit) {
    case 0: x = (int16_t)val; break;
    case 1: y = (int16_t)val; break;
    case 2:
      if ((val & 0xffff) == 0) {
        *bad = 0;
        return BX_BadValue;
      }
      ww = (int)(val & 0xffff);
      break;
    case 3:
      if ((val & 0xffff) == 0) {
        *bad = 0;
        return BX_BadValue;
      }
      hh = (int)(val & 0xffff);
      break;
    case 4: bw = (int)(val & 0xffff); break;
    case 5:
      sibid = val;
      sib = __bx_window_get(r, val);
      if (!sib) {
        *bad = val;
        return BX_BadWindow;
      }
      break;
    case 6:
      if (val > 4) {
        *bad = val;
        return BX_BadValue;
      }
      mode = (int)val;
      break;
    }
  }
  if (sibid && (mode < 0 || sib->parent != w->parent || sib == w))
    return BX_BadMatch;
  if ((mask & 0x10) && w->cls == 2 && bw != 0)
    return BX_BadMatch;
  if (w == root)
    return 0;
  bx_client *rd = w->override_redirect ? NULL : redirector(w->parent, r->c, BX_SubstructureRedirectMask);
  if (rd) {
    unsigned char ev[32];
    memset(ev, 0, sizeof ev);
    ev[0] = BX_ConfigureRequest;
    ev[1] = (unsigned char)(mode < 0 ? 0 : mode);
    bx_put32le(ev + 4, w->parent->d.r.id);
    bx_put32le(ev + 8, w->d.r.id);
    bx_put32le(ev + 12, sibid);
    ev[16] = (unsigned char)x;
    ev[17] = (unsigned char)(x >> 8);
    ev[18] = (unsigned char)y;
    ev[19] = (unsigned char)(y >> 8);
    ev[20] = (unsigned char)ww;
    ev[21] = (unsigned char)(ww >> 8);
    ev[22] = (unsigned char)hh;
    ev[23] = (unsigned char)(hh >> 8);
    ev[24] = (unsigned char)bw;
    ev[25] = (unsigned char)(bw >> 8);
    ev[26] = (unsigned char)mask;
    ev[27] = (unsigned char)(mask >> 8);
    __bx_event(rd, ev);
    return 0;
  }
  if ((ww != w->d.width || hh != w->d.height)) {
    bx_client *rr = redirector(w, r->c, BX_ResizeRedirectMask);
    if (rr) {
      unsigned char ev[32];
      memset(ev, 0, sizeof ev);
      ev[0] = BX_ResizeRequest;
      bx_put32le(ev + 4, w->d.r.id);
      ev[8] = (unsigned char)ww;
      ev[9] = (unsigned char)(ww >> 8);
      ev[10] = (unsigned char)hh;
      ev[11] = (unsigned char)(hh >> 8);
      __bx_event(rr, ev);
      ww = w->d.width;
      hh = w->d.height;
    }
  }
  if (w->parent == root)
    __bx_wm_configure(w, mask, &x, &y, &ww, &hh);
  snap *sn = configure_snap(w);
  int restacked = mode >= 0 ? restack(w, sib, mode) : 0;
  do_configure(w, x, y, ww, hh, bw, restacked, 0, sn);
  return 0;
}

int __bx_CirculateWindow(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  int dir = R8(r, 1);
  if (dir > 1) {
    *bad = (uint32_t)dir;
    return BX_BadValue;
  }
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  bx_window *c = NULL;
  if (dir == 0) {   /* RaiseLowest: the lowest mapped child occluded by another */
    for (bx_window *k = w->first; k && !c; k = k->next)
      if (k->mapped)
        for (bx_window *s = k->next; s; s = s->next)
          if (s->mapped && overlaps(s, k)) {
            c = k;
            break;
          }
  } else {   /* LowerHighest */
    for (bx_window *k = w->last; k && !c; k = k->prev)
      if (k->mapped)
        for (bx_window *s = k->prev; s; s = s->prev)
          if (s->mapped && overlaps(s, k)) {
            c = k;
            break;
          }
  }
  if (!c)
    return 0;
  bx_client *rd = redirector(w, r->c, BX_SubstructureRedirectMask);
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  if (rd) {
    ev[0] = BX_CirculateRequest;
    bx_put32le(ev + 4, w->d.r.id);
    bx_put32le(ev + 8, c->d.r.id);
    ev[16] = (unsigned char)dir;
    __bx_event(rd, ev);
    return 0;
  }
  snap *sn = __bx_viewable(w) && w != root ? snap_begin(w) : NULL;
  unlink_sibling(c);
  link_above(c, dir == 0 ? w->last : NULL);
  if (w == root && c->host && c->mapped)
    __bx_host_raise(c, dir == 0);
  ev[0] = BX_CirculateNotify;
  bx_put32le(ev + 8, c->d.r.id);
  ev[16] = (unsigned char)dir;
  __bx_structure_event(c, ev);
  snap_end(sn, NULL, 0, 0);
  return 0;
}

int __bx_ReparentWindow(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t wid = R32(r, 4), pid = R32(r, 8);
  int x = (int16_t)R16(r, 12), y = (int16_t)R16(r, 14);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  bx_window *p = __bx_window_get(r, pid);
  if (!p) {
    *bad = pid;
    return BX_BadWindow;
  }
  if (w == root || p == w || is_inferior(p, w))
    return BX_BadMatch;
  if (w->bg_mode == 3 && p->d.depth != w->d.depth)
    return BX_BadMatch;
  if (w->cls == 1 && p->cls == 2)
    return BX_BadMatch;
  int was_mapped = w->mapped;
  if (was_mapped)
    unmap_window(w, 0, 1);
  bx_window *old = w->parent;
  unlink_sibling(w);
  if (old == root && w->host)
    __bx_host_destroy(w);
  w->parent = p;
  w->x = x;
  w->y = y;
  link_above(w, p->last);
  if (p == root)
    __bx_host_create(w);
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_ReparentNotify;
  bx_put32le(ev + 8, w->d.r.id);
  bx_put32le(ev + 12, p->d.r.id);
  ev[16] = (unsigned char)x;
  ev[17] = (unsigned char)(x >> 8);
  ev[18] = (unsigned char)y;
  ev[19] = (unsigned char)(y >> 8);
  ev[20] = w->override_redirect;
  bx_put32le(ev + 4, w->d.r.id);
  __bx_deliver(w, BX_StructureNotifyMask, ev, NULL);
  bx_put32le(ev + 4, old->d.r.id);
  __bx_deliver(old, BX_SubstructureNotifyMask, ev, NULL);
  if (p != old) {
    bx_put32le(ev + 4, p->d.r.id);
    __bx_deliver(p, BX_SubstructureNotifyMask, ev, NULL);
  }
  if (was_mapped)
    map_window(w);
  return 0;
}

int __bx_GetGeometry(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  int err = 0;
  bx_drawable *d = __bx_drawable_get(r, id, &err);
  if (!d) {
    *bad = id;
    return err;
  }
  unsigned char *p = __bx_reply(r->c, 0);
  if (!p)
    return 0;
  p[1] = d->depth;
  bx_wr32(r->c, p + 8, root->d.r.id);
  if (d->is_window) {
    bx_window *w = (bx_window *)d;
    bx_wr16(r->c, p + 12, (uint32_t)w->x);
    bx_wr16(r->c, p + 14, (uint32_t)w->y);
    bx_wr16(r->c, p + 20, (uint32_t)w->bw);
  }
  bx_wr16(r->c, p + 16, (uint32_t)d->width);
  bx_wr16(r->c, p + 18, (uint32_t)d->height);
  return 0;
}

int __bx_QueryTree(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  int n = 0;
  for (bx_window *c = w->first; c; c = c->next)
    n++;
  unsigned char *p = __bx_reply(r->c, (size_t)n * 4);
  if (!p)
    return 0;
  bx_wr32(r->c, p + 8, root->d.r.id);
  bx_wr32(r->c, p + 12, w->parent ? w->parent->d.r.id : 0);
  bx_wr16(r->c, p + 16, (uint32_t)n);
  int i = 0;
  for (bx_window *c = w->first; c; c = c->next, i++)
    bx_wr32(r->c, p + 32 + 4 * i, c->d.r.id);
  return 0;
}

/* ---- SendEvent ---- */

int __bx_SendEvent(bx_req *r, uint32_t *bad) {
  if (r->len != 44)
    return BX_BadLength;
  int propagate = R8(r, 1);
  uint32_t dest = R32(r, 4), mask = R32(r, 8);
  if (propagate > 1) {
    *bad = (uint32_t)propagate;
    return BX_BadValue;
  }
  if (mask & ~BX_AllEventMask) {
    *bad = mask;
    return BX_BadValue;
  }
  unsigned char ev[32];
  memcpy(ev, r->p + 12, 32);
  int code = ev[0] & 0x7f;
  if (code < 2 || (code > BX_MappingNotify && code < 64) || code == BX_GenericEvent) {
    *bad = ev[0];
    return BX_BadValue;
  }
  if (r->c->swap) {
    /* to host order (the swap is its own inverse) */
    __bx_swap_event(ev);
  }
  ev[0] = (unsigned char)(code | 0x80);
  bx_window *w;
  bx_window *focus_stop = NULL;
  if (dest == 0) {
    w = __bx.pointer_win ? __bx.pointer_win : root;
  } else if (dest == 1) {
    if (__bx.focus == 0)
      return 0;
    bx_window *f = __bx.focus == 1 ? root : __bx_lookup(__bx.focus, BX_RES_WINDOW);
    if (!f)
      return 0;
    bx_window *pw = __bx.pointer_win;
    w = pw && (pw == f || is_inferior(pw, f)) ? pw : f;
    focus_stop = f;
  } else {
    w = __bx_window_get(r, dest);
    if (!w) {
      *bad = dest;
      return BX_BadWindow;
    }
  }
  if (code == BX_ClientMessage && ev[1] == 32) {
    if (w == root)
      __bx_wm_client_message(ev);
    else if (w->d.r.id == BX_CLIP_WINDOW)
      __bx_clip_client_message(ev);
  }
  if (mask == 0) {
    bx_client *owner = w->d.r.owner;
    if (owner && owner->state == 1) {
      if (owner->index == 0)
        return 0;
      __bx_event(owner, ev);
    } else if (!owner && w == root) {
      /* the root belongs to the server: nobody to send to */
    }
    if ((code == BX_SelectionNotify) && w->d.r.id == BX_CLIP_WINDOW)
      __bx_clip_selection_notify(ev);
    return 0;
  }
  for (;;) {
    if (__bx_deliver(w, mask, ev, NULL))
      break;
    if (!propagate || !w->parent || w == focus_stop)
      break;
    if (w->dont_propagate & mask)
      break;
    w = w->parent;
  }
  if ((code == BX_SelectionNotify) && w->d.r.id == BX_CLIP_WINDOW)
    __bx_clip_selection_notify(ev);
  return 0;
}

/* ---- grabs ---- */

typedef struct pgrab {
  struct pgrab *next;
  bx_window *w;
  bx_client *c;
  int key;           /* 1: GrabKey, 0: GrabButton */
  int detail;        /* button or keycode, 0 = Any */
  uint32_t mods;     /* 0x8000 = AnyModifier */
  int owner_events;
  uint32_t mask;
  bx_window *confine;
  bx_cursor *cursor;
} pgrab;
static pgrab *pgrabs;

static void ungrab_pointer(void) {
  if (!__bx.pgrab_client)
    return;
  __bx.pgrab_client = NULL;
  __bx.pgrab_win = NULL;
  __bx.pgrab_implicit = 0;
  if (__bx.pgrab_cursor)
    __bx_cursor_unref(__bx.pgrab_cursor);
  __bx.pgrab_cursor = NULL;
  __bx_host_capture(0);
  if (__bx.pointer_win)
    __bx_host_cursor(__bx.pointer_win);
}

static void grabs_window_gone(bx_window *w) {
  if (__bx.pgrab_win == w || __bx.pgrab_confine == w)
    ungrab_pointer();
  if (__bx.kgrab_win == w) {
    __bx.kgrab_client = NULL;
    __bx.kgrab_win = NULL;
  }
  for (pgrab **pp = &pgrabs; *pp;) {
    pgrab *g = *pp;
    if (g->w == w || g->confine == w) {
      *pp = g->next;
      if (g->cursor)
        __bx_cursor_unref(g->cursor);
      free(g);
    } else {
      pp = &g->next;
    }
  }
}

static int grab_status_check(bx_req *r, bx_window *w, uint32_t time, int pointer) {
  bx_client *holder = pointer ? __bx.pgrab_client : __bx.kgrab_client;
  if (holder && holder != r->c)
    return 1;   /* AlreadyGrabbed */
  if (time && (int32_t)(time - __bx.last_time) > 0 && __bx.last_time)
    return 2;   /* InvalidTime */
  if (!__bx_viewable(w))
    return 3;   /* NotViewable */
  return 0;
}

int __bx_GrabPointer(bx_req *r, uint32_t *bad) {
  if (r->len != 24)
    return BX_BadLength;
  int owner = R8(r, 1);
  uint32_t wid = R32(r, 4), mask = R16(r, 8), confine = R32(r, 12), cur = R32(r, 16), time = R32(r, 20);
  int pmode = R8(r, 10), kmode = R8(r, 11);
  if (owner > 1) {
    *bad = (uint32_t)owner;
    return BX_BadValue;
  }
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (mask & ~0x7ffcu & 0xffffu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (pmode > 1 || kmode > 1) {
    *bad = (uint32_t)(pmode > 1 ? pmode : kmode);
    return BX_BadValue;
  }
  bx_window *cw = NULL;
  if (confine) {
    cw = __bx_window_get(r, confine);
    if (!cw) {
      *bad = confine;
      return BX_BadWindow;
    }
  }
  bx_cursor *cu = NULL;
  if (cur) {
    cu = __bx_lookup(cur, BX_RES_CURSOR);
    if (!cu) {
      *bad = cur;
      return BX_BadCursor;
    }
  }
  int st = grab_status_check(r, w, time, 1);
  if (!st && cw && !__bx_viewable(cw))
    st = 3;
  if (!st) {
    if (__bx.pgrab_cursor)
      __bx_cursor_unref(__bx.pgrab_cursor);
    __bx.pgrab_client = r->c;
    __bx.pgrab_win = w;
    __bx.pgrab_mask = mask;
    __bx.pgrab_owner_events = owner;
    __bx.pgrab_implicit = 0;
    __bx.pgrab_confine = cw;
    __bx.pgrab_cursor = cu;
    if (cu)
      cu->refs++;
    __bx_host_capture(1);
    __bx_host_cursor(__bx.pointer_win ? __bx.pointer_win : w);
  }
  unsigned char *p = __bx_reply(r->c, 0);
  if (p)
    p[1] = (unsigned char)st;
  return 0;
}

int __bx_UngrabPointer(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len != 8)
    return BX_BadLength;
  if (__bx.pgrab_client == r->c)
    ungrab_pointer();
  return 0;
}

int __bx_ChangeActivePointerGrab(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t cur = R32(r, 4), mask = R16(r, 12);
  bx_cursor *cu = NULL;
  if (cur) {
    cu = __bx_lookup(cur, BX_RES_CURSOR);
    if (!cu) {
      *bad = cur;
      return BX_BadCursor;
    }
  }
  if (mask & ~0x7ffcu & 0xffffu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (__bx.pgrab_client == r->c) {
    __bx.pgrab_mask = mask;
    if (__bx.pgrab_cursor)
      __bx_cursor_unref(__bx.pgrab_cursor);
    __bx.pgrab_cursor = cu;
    if (cu)
      cu->refs++;
  }
  return 0;
}

int __bx_GrabKeyboard(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  int owner = R8(r, 1);
  uint32_t wid = R32(r, 4), time = R32(r, 8);
  int pmode = R8(r, 12), kmode = R8(r, 13);
  if (owner > 1) {
    *bad = (uint32_t)owner;
    return BX_BadValue;
  }
  if (pmode > 1 || kmode > 1) {
    *bad = (uint32_t)(pmode > 1 ? pmode : kmode);
    return BX_BadValue;
  }
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  int st = grab_status_check(r, w, time, 0);
  if (!st) {
    __bx.kgrab_client = r->c;
    __bx.kgrab_win = w;
    __bx.kgrab_owner_events = owner;
  }
  unsigned char *p = __bx_reply(r->c, 0);
  if (p)
    p[1] = (unsigned char)st;
  return 0;
}

int __bx_UngrabKeyboard(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len != 8)
    return BX_BadLength;
  if (__bx.kgrab_client == r->c) {
    __bx.kgrab_client = NULL;
    __bx.kgrab_win = NULL;
  }
  return 0;
}

static int add_pgrab(bx_req *r, bx_window *w, int key, int detail, uint32_t mods, int owner, uint32_t mask,
                     bx_window *confine, bx_cursor *cu) {
  for (pgrab *g = pgrabs; g; g = g->next)
    if (g->w == w && g->key == key && g->detail == detail && g->mods == mods) {
      if (g->c != r->c)
        return BX_BadAccess;
      g->owner_events = owner;
      g->mask = mask;
      g->confine = confine;
      if (g->cursor)
        __bx_cursor_unref(g->cursor);
      g->cursor = cu;
      if (cu)
        cu->refs++;
      return 0;
    }
  pgrab *g = calloc(1, sizeof *g);
  if (!g)
    return BX_BadAlloc;
  g->w = w;
  g->c = r->c;
  g->key = key;
  g->detail = detail;
  g->mods = mods;
  g->owner_events = owner;
  g->mask = mask;
  g->confine = confine;
  g->cursor = cu;
  if (cu)
    cu->refs++;
  g->next = pgrabs;
  pgrabs = g;
  return 0;
}

static void del_pgrab(bx_req *r, bx_window *w, int key, int detail, uint32_t mods) {
  for (pgrab **pp = &pgrabs; *pp;) {
    pgrab *g = *pp;
    if (g->w == w && g->key == key && g->c == r->c && (detail == 0 || g->detail == detail) &&
        (mods == 0x8000 || g->mods == mods)) {
      *pp = g->next;
      if (g->cursor)
        __bx_cursor_unref(g->cursor);
      free(g);
    } else {
      pp = &g->next;
    }
  }
}

int __bx_GrabButton(bx_req *r, uint32_t *bad) {
  if (r->len != 24)
    return BX_BadLength;
  int owner = R8(r, 1);
  uint32_t wid = R32(r, 4), mask = R16(r, 8), confine = R32(r, 12), cur = R32(r, 16);
  int pmode = R8(r, 10), kmode = R8(r, 11), button = R8(r, 20);
  uint32_t mods = R16(r, 22);
  if (owner > 1 || pmode > 1 || kmode > 1) {
    *bad = (uint32_t)(owner > 1 ? owner : pmode > 1 ? pmode : kmode);
    return BX_BadValue;
  }
  if (mods != 0x8000 && (mods & ~0xffu)) {
    *bad = mods;
    return BX_BadValue;
  }
  if (mask & ~0x7ffcu & 0xffffu) {
    *bad = mask;
    return BX_BadValue;
  }
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  bx_window *cw = NULL;
  if (confine && !(cw = __bx_window_get(r, confine))) {
    *bad = confine;
    return BX_BadWindow;
  }
  bx_cursor *cu = NULL;
  if (cur && !(cu = __bx_lookup(cur, BX_RES_CURSOR))) {
    *bad = cur;
    return BX_BadCursor;
  }
  return add_pgrab(r, w, 0, button, mods, owner, mask, cw, cu);
}

int __bx_UngrabButton(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  uint32_t wid = R32(r, 4), mods = R16(r, 8);
  if (mods != 0x8000 && (mods & ~0xffu)) {
    *bad = mods;
    return BX_BadValue;
  }
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  del_pgrab(r, w, 0, R8(r, 1), mods);
  return 0;
}

int __bx_GrabKey(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  int owner = R8(r, 1);
  uint32_t wid = R32(r, 4), mods = R16(r, 8);
  int key = R8(r, 10), pmode = R8(r, 11), kmode = R8(r, 12);
  if (owner > 1 || pmode > 1 || kmode > 1) {
    *bad = (uint32_t)(owner > 1 ? owner : pmode > 1 ? pmode : kmode);
    return BX_BadValue;
  }
  if (mods != 0x8000 && (mods & ~0xffu)) {
    *bad = mods;
    return BX_BadValue;
  }
  if (key != 0 && key < 8) {
    *bad = (uint32_t)key;
    return BX_BadValue;
  }
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  return add_pgrab(r, w, 1, key, mods, owner, 0, NULL, NULL);
}

int __bx_UngrabKey(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  uint32_t wid = R32(r, 4), mods = R16(r, 8);
  int key = R8(r, 1);
  if (mods != 0x8000 && (mods & ~0xffu)) {
    *bad = mods;
    return BX_BadValue;
  }
  if (key != 0 && key < 8) {
    *bad = (uint32_t)key;
    return BX_BadValue;
  }
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  del_pgrab(r, w, 1, key, mods);
  return 0;
}

int __bx_AllowEvents(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  if (R8(r, 1) > 7) {
    *bad = R8(r, 1);
    return BX_BadValue;
  }
  return 0;   /* events are never frozen in BX-1 (synchronous grabs act as asynchronous) */
}

/* ---- pointer queries ---- */

static uint32_t hint_clients[BX_MAX_CLIENTS / 32];   /* MotionNotify hint already sent */

int __bx_QueryPointer(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  hint_clients[r->c->index / 32] &= ~(1u << (r->c->index % 32));
  int rx, ry;
  pointer_root_pos(&rx, &ry);
  int ox, oy;
  __bx_abs_origin(w, &ox, &oy);
  bx_window *pw = __bx.pointer_win ? __bx.pointer_win : root;
  bx_window *child = child_toward(w, pw);
  unsigned char *p = __bx_reply(r->c, 0);
  if (!p)
    return 0;
  p[1] = 1;
  bx_wr32(r->c, p + 8, root->d.r.id);
  bx_wr32(r->c, p + 12, child ? child->d.r.id : 0);
  bx_wr16(r->c, p + 16, (uint32_t)rx);
  bx_wr16(r->c, p + 18, (uint32_t)ry);
  bx_wr16(r->c, p + 20, (uint32_t)(rx - ox));
  bx_wr16(r->c, p + 22, (uint32_t)(ry - oy));
  bx_wr16(r->c, p + 24, key_state());
  return 0;
}

int __bx_GetMotionEvents(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  if (!__bx_window_get(r, wid)) {
    *bad = wid;
    return BX_BadWindow;
  }
  __bx_reply(r->c, 0);   /* no motion history buffer */
  return 0;
}

int __bx_TranslateCoordinates(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t sid = R32(r, 4), did = R32(r, 8);
  int x = (int16_t)R16(r, 12), y = (int16_t)R16(r, 14);
  bx_window *s = __bx_window_get(r, sid);
  if (!s) {
    *bad = sid;
    return BX_BadWindow;
  }
  bx_window *d = __bx_window_get(r, did);
  if (!d) {
    *bad = did;
    return BX_BadWindow;
  }
  int sx, sy, dx, dy;
  __bx_abs_origin(s, &sx, &sy);
  __bx_abs_origin(d, &dx, &dy);
  int rx = x + sx, ry = y + sy;
  bx_window *child = NULL;
  for (bx_window *c = d->last; c; c = c->prev) {
    if (!c->mapped)
      continue;
    int cx = dx + c->x, cy = dy + c->y;
    if (rx >= cx && ry >= cy && rx < cx + c->d.width + 2 * c->bw && ry < cy + c->d.height + 2 * c->bw) {
      child = c;
      break;
    }
  }
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    p[1] = 1;
    bx_wr32(r->c, p + 8, child ? child->d.r.id : 0);
    bx_wr16(r->c, p + 12, (uint32_t)(rx - dx));
    bx_wr16(r->c, p + 14, (uint32_t)(ry - dy));
  }
  return 0;
}

int __bx_WarpPointer(bx_req *r, uint32_t *bad) {
  if (r->len != 24)
    return BX_BadLength;
  uint32_t sid = R32(r, 4), did = R32(r, 8);
  int sx = (int16_t)R16(r, 12), sy = (int16_t)R16(r, 14), sw = R16(r, 16), sh = R16(r, 18);
  int dx = (int16_t)R16(r, 20), dy = (int16_t)R16(r, 22);
  bx_window *s = NULL, *d = NULL;
  if (sid && !(s = __bx_window_get(r, sid))) {
    *bad = sid;
    return BX_BadWindow;
  }
  if (did && !(d = __bx_window_get(r, did))) {
    *bad = did;
    return BX_BadWindow;
  }
  int rx, ry;
  pointer_root_pos(&rx, &ry);
  if (s) {
    int ox, oy;
    __bx_abs_origin(s, &ox, &oy);
    int w = sw ? sw : s->d.width - sx, h = sh ? sh : s->d.height - sy;
    if (rx < ox + sx || ry < oy + sy || rx >= ox + sx + w || ry >= oy + sy + h)
      return 0;
  }
  if (d) {
    int ox, oy;
    __bx_abs_origin(d, &ox, &oy);
    rx = ox + dx;
    ry = oy + dy;
  } else {
    rx += dx;
    ry += dy;
  }
  __bx_host_warp(rx, ry);
  return 0;
}

/* ---- focus ---- */

static void focus_event(int type, bx_window *w, int detail, int mode) {
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = (unsigned char)type;
  ev[1] = (unsigned char)detail;
  bx_put32le(ev + 4, w->d.r.id);
  ev[8] = (unsigned char)mode;
  __bx_deliver(w, BX_FocusChangeMask, ev, NULL);
}

/* focus moves from old (id: 0 None, 1 PointerRoot, else window) to new */
static void set_focus(uint32_t nf, int revert, uint32_t time, int mode) {
  uint32_t of = __bx.focus;
  __bx.focus = nf;
  __bx.focus_revert = (uint8_t)revert;
  __bx.focus_time = time;
  if (of == nf)
    return;
  bx_window *ow = of > 1 ? __bx_lookup(of, BX_RES_WINDOW) : NULL;
  bx_window *nw = nf > 1 ? __bx_lookup(nf, BX_RES_WINDOW) : NULL;
  /* a simplified version of the protocol's focus event sequence: the old
   * window and its ancestors get FocusOut, the new window and its
   * ancestors FocusIn, with the Ancestor/Inferior/Nonlinear details */
  if (ow && nw && is_inferior(nw, ow)) {
    focus_event(BX_FocusOut, ow, 2, mode);   /* Inferior */
    bx_window *path[64];
    int n = 0;
    for (bx_window *x = nw->parent; x && x != ow && n < 64; x = x->parent)
      path[n++] = x;
    while (n > 0)
      focus_event(BX_FocusIn, path[--n], 1, mode);   /* Virtual */
    focus_event(BX_FocusIn, nw, 0, mode);           /* Ancestor */
    return;
  }
  if (ow && nw && is_inferior(ow, nw)) {
    focus_event(BX_FocusOut, ow, 0, mode);
    for (bx_window *x = ow->parent; x && x != nw; x = x->parent)
      focus_event(BX_FocusOut, x, 1, mode);
    focus_event(BX_FocusIn, nw, 2, mode);
    return;
  }
  if (ow) {
    focus_event(BX_FocusOut, ow, 3, mode);   /* Nonlinear */
    for (bx_window *x = ow->parent; x; x = x->parent) {
      if (nw && (nw == x || is_inferior(nw, x)))
        break;
      focus_event(BX_FocusOut, x, 4, mode);   /* NonlinearVirtual */
    }
  }
  if (nw) {
    bx_window *path[64];
    int n = 0;
    for (bx_window *x = nw->parent; x && n < 64; x = x->parent) {
      if (ow && (ow == x || is_inferior(ow, x)))
        break;
      path[n++] = x;
    }
    while (n > 0)
      focus_event(BX_FocusIn, path[--n], 4, mode);
    focus_event(BX_FocusIn, nw, 3, mode);
  } else if (nf == 1 || nf == 0) {
    focus_event(BX_FocusIn, root, nf == 1 ? 6 : 7, mode);   /* PointerRoot / None */
  }
}

static void focus_window_gone(bx_window *w) {
  if (__bx.focus != w->d.r.id)
    return;
  uint32_t nf;
  switch (__bx.focus_revert) {
  case 0: nf = 0; break;                 /* RevertToNone */
  case 1: nf = 1; break;                 /* RevertToPointerRoot */
  default: {                             /* RevertToParent: the nearest viewable ancestor */
    bx_window *p = w->parent;
    while (p && p != root && !__bx_viewable(p))
      p = p->parent;
    nf = p ? p->d.r.id : 1;
    break;
  }
  }
  __bx.focus = 0;   /* w itself is going: no FocusOut for it */
  set_focus(nf, 0, __bx_time(), 0);
}

int __bx_SetInputFocus(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  int revert = R8(r, 1);
  uint32_t fid = R32(r, 4), time = R32(r, 8);
  if (revert > 2) {
    *bad = (uint32_t)revert;
    return BX_BadValue;
  }
  bx_window *w = NULL;
  if (fid > 1) {
    w = __bx_window_get(r, fid);
    if (!w) {
      *bad = fid;
      return BX_BadWindow;
    }
    if (!__bx_viewable(w))
      return BX_BadMatch;
  }
  uint32_t now = __bx_time();
  if (time == 0)
    time = now;
  if ((int32_t)(time - __bx.focus_time) < 0 || (int32_t)(time - now) > 0)
    return 0;
  set_focus(fid, revert, time, 0);
  if (w) {
    bx_window *t = __bx_toplevel(w);
    if (t && t->host)
      __bx_host_focus(t);
  }
  return 0;
}

int __bx_GetInputFocus(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len != 4)
    return BX_BadLength;
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    p[1] = __bx.focus_revert;
    bx_wr32(r->c, p + 8, __bx.focus);
  }
  return 0;
}

/* ---- ClearArea ---- */

int __bx_ClearArea(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  int exposures = R8(r, 1);
  uint32_t wid = R32(r, 4);
  int x = (int16_t)R16(r, 8), y = (int16_t)R16(r, 10), w = R16(r, 12), h = R16(r, 14);
  if (exposures > 1) {
    *bad = (uint32_t)exposures;
    return BX_BadValue;
  }
  bx_window *win = __bx_window_get(r, wid);
  if (!win) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (win->cls == 2)
    return BX_BadMatch;
  if (w == 0)
    w = win->d.width - x;
  if (h == 0)
    h = win->d.height - y;
  if (w <= 0 || h <= 0)
    return 0;
  bx_rect a = {x, y, x + w, y + h};
  bx_region g;
  if (__bx_visible_region(win, 0, &g) < 0)
    return BX_BadAlloc;
  __bx_region_intersect(&g, &a);
  __bx_region_canon(&g);
  for (int i = 0; i < g.n; i++)
    __bx_paint_background(win, &g.r[i]);
  if (exposures)
    send_expose(win, &g);
  __bx_region_free(&g);
  return 0;
}

/* ---- input from the host ---- */

static void fill_pointer_event(unsigned char *ev, int type, int detail, bx_window *evw, bx_window *src, int rx,
                               int ry, uint32_t state, uint32_t time) {
  memset(ev, 0, 32);
  ev[0] = (unsigned char)type;
  ev[1] = (unsigned char)detail;
  bx_put32le(ev + 4, time);
  bx_put32le(ev + 8, root->d.r.id);
  bx_put32le(ev + 12, evw->d.r.id);
  bx_window *child = child_toward(evw, src);
  bx_put32le(ev + 16, child ? child->d.r.id : 0);
  int ox, oy;
  __bx_abs_origin(evw, &ox, &oy);
  ev[20] = (unsigned char)rx;
  ev[21] = (unsigned char)(rx >> 8);
  ev[22] = (unsigned char)ry;
  ev[23] = (unsigned char)(ry >> 8);
  ev[24] = (unsigned char)(rx - ox);
  ev[25] = (unsigned char)((rx - ox) >> 8);
  ev[26] = (unsigned char)(ry - oy);
  ev[27] = (unsigned char)((ry - oy) >> 8);
  ev[28] = (unsigned char)state;
  ev[29] = (unsigned char)(state >> 8);
  ev[30] = 1;   /* same screen */
}

static uint32_t motion_mask(uint32_t state) {
  uint32_t m = BX_PointerMotionMask;
  if (state & 0x1f00)
    m |= BX_ButtonMotionMask;
  for (int b = 0; b < 5; b++)
    if (state & (BX_Button1Mask << b))
      m |= BX_Button1MotionMask << b;
  return m;
}

/* delivers a device event from src upwards; returns the window it went to */
static bx_window *deliver_device(int type, int detail, bx_window *src, uint32_t mask, int rx, int ry,
                                 uint32_t state, uint32_t time, bx_window *stop, bx_client **got) {
  unsigned char ev[32];
  for (bx_window *w = src; w; w = w->parent) {
    int delivered = 0;
    for (bx_evsel *s = w->sel; s; s = s->next) {
      if (!(s->mask & mask))
        continue;
      fill_pointer_event(ev, type, detail, w, src, rx, ry, state, time);
      if (type == BX_MotionNotify && (s->mask & BX_PointerMotionHintMask)) {
        int ci = s->c->index;
        if (hint_clients[ci / 32] & (1u << (ci % 32)))
          continue;
        hint_clients[ci / 32] |= 1u << (ci % 32);
        ev[1] = 1;   /* Hint */
      }
      __bx_event(s->c, ev);
      if (got && !*got)
        *got = s->c;
      delivered = 1;
    }
    if (delivered)
      return w;
    if (w == stop || (w->dont_propagate & mask))
      break;
  }
  return NULL;
}

/* during an active pointer grab */
static void deliver_grabbed(int type, int detail, bx_window *src, uint32_t mask, int rx, int ry, uint32_t state,
                            uint32_t time) {
  bx_client *gc = __bx.pgrab_client;
  if (__bx.pgrab_owner_events) {
    /* normal delivery, restricted to the grabbing client */
    unsigned char ev[32];
    for (bx_window *w = src; w; w = w->parent) {
      bx_evsel *s = sel_of(w, gc);
      if (s && (s->mask & mask)) {
        fill_pointer_event(ev, type, detail, w, src, rx, ry, state, time);
        __bx_event(gc, ev);
        return;
      }
      if (w->dont_propagate & mask)
        break;
    }
  }
  if (__bx.pgrab_mask & mask) {
    unsigned char ev[32];
    fill_pointer_event(ev, type, detail, __bx.pgrab_win, src, rx, ry, state, time);
    __bx_event(gc, ev);
  }
}

/* Enter/Leave between a and b (either may be NULL = outside BX: the root) */
static void crossing_event(int type, bx_window *w, int detail, bx_window *child, int rx, int ry, uint32_t state,
                           uint32_t time, int mode) {
  uint32_t mask = type == BX_EnterNotify ? BX_EnterWindowMask : BX_LeaveWindowMask;
  if (!(window_masks(w) & mask))
    return;
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = (unsigned char)type;
  ev[1] = (unsigned char)detail;
  bx_put32le(ev + 4, time);
  bx_put32le(ev + 8, root->d.r.id);
  bx_put32le(ev + 12, w->d.r.id);
  bx_put32le(ev + 16, child ? child->d.r.id : 0);
  int ox, oy;
  __bx_abs_origin(w, &ox, &oy);
  ev[20] = (unsigned char)rx;
  ev[21] = (unsigned char)(rx >> 8);
  ev[22] = (unsigned char)ry;
  ev[23] = (unsigned char)(ry >> 8);
  ev[24] = (unsigned char)(rx - ox);
  ev[25] = (unsigned char)((rx - ox) >> 8);
  ev[26] = (unsigned char)(ry - oy);
  ev[27] = (unsigned char)((ry - oy) >> 8);
  ev[28] = (unsigned char)state;
  ev[29] = (unsigned char)(state >> 8);
  ev[30] = (unsigned char)mode;
  int focus = 0;
  if (__bx.focus > 1) {
    bx_window *f = __bx_lookup(__bx.focus, BX_RES_WINDOW);
    focus = f && (f == w || is_inferior(w, f));
  } else if (__bx.focus == 1) {
    focus = 1;
  }
  ev[31] = (unsigned char)(2 | (focus ? 1 : 0));
  if (__bx.pgrab_client && !__bx.pgrab_owner_events) {
    if (w == __bx.pgrab_win && (__bx.pgrab_mask & mask))
      __bx_event(__bx.pgrab_client, ev);
    return;
  }
  __bx_deliver(w, mask, ev, NULL);
}

static void pointer_moved_to(bx_window *b, int rx, int ry, uint32_t state, uint32_t time) {
  bx_window *a = __bx.pointer_win ? __bx.pointer_win : root;
  if (!b)
    b = root;
  if (a == b)
    return;
  __bx.pointer_win = b;
  if (is_inferior(b, a)) {
    crossing_event(BX_LeaveNotify, a, 2, child_toward(a, b), rx, ry, state, time, 0);   /* Inferior */
    bx_window *path[256];
    int n = 0;
    for (bx_window *x = b->parent; x && x != a && n < 256; x = x->parent)
      path[n++] = x;
    while (n > 0) {
      bx_window *x = path[--n];
      crossing_event(BX_EnterNotify, x, 1, child_toward(x, b), rx, ry, state, time, 0);   /* Virtual */
    }
    crossing_event(BX_EnterNotify, b, 0, NULL, rx, ry, state, time, 0);   /* Ancestor */
  } else if (is_inferior(a, b)) {
    crossing_event(BX_LeaveNotify, a, 0, NULL, rx, ry, state, time, 0);
    for (bx_window *x = a->parent; x && x != b; x = x->parent)
      crossing_event(BX_LeaveNotify, x, 1, child_toward(x, a), rx, ry, state, time, 0);
    crossing_event(BX_EnterNotify, b, 2, child_toward(b, a), rx, ry, state, time, 0);
  } else {
    crossing_event(BX_LeaveNotify, a, 3, NULL, rx, ry, state, time, 0);   /* Nonlinear */
    bx_window *common = a->parent;
    while (common && !(b == common || is_inferior(b, common)))
      common = common->parent;
    for (bx_window *x = a->parent; x && x != common; x = x->parent)
      crossing_event(BX_LeaveNotify, x, 4, NULL, rx, ry, state, time, 0);   /* NonlinearVirtual */
    bx_window *path[256];
    int n = 0;
    for (bx_window *x = b->parent; x && x != common && n < 256; x = x->parent)
      path[n++] = x;
    while (n > 0)
      crossing_event(BX_EnterNotify, path[--n], 4, NULL, rx, ry, state, time, 0);
    crossing_event(BX_EnterNotify, b, 3, NULL, rx, ry, state, time, 0);
  }
  __bx_host_cursor(b);
}

static bx_window *source_at(bx_window *top, int rx, int ry) {
  if (!top || top->destroyed || !top->mapped)
    return root;
  int ox, oy;
  __bx_abs_origin(top, &ox, &oy);
  if (rx < ox || ry < oy || rx >= ox + top->d.width || ry >= oy + top->d.height)
    return __bx.pgrab_client ? top : root;
  return window_at(top, rx, ry);
}

void __bx_input_motion(bx_window *top, int x, int y, uint32_t state, uint32_t time) {
  int ox, oy;
  __bx_abs_origin(top, &ox, &oy);
  int rx = ox + x, ry = oy + y;
  __bx.ptr_x = rx;
  __bx.ptr_y = ry;
  state = key_state();
  (void)state;
  uint32_t st = key_state();
  bx_window *src = source_at(top, rx, ry);
  pointer_moved_to(src, rx, ry, st, time);
  uint32_t mask = motion_mask(st);
  if (__bx.pgrab_client)
    deliver_grabbed(BX_MotionNotify, 0, src, mask, rx, ry, st, time);
  else
    deliver_device(BX_MotionNotify, 0, src, mask, rx, ry, st, time, NULL, NULL);
}

void __bx_input_leave(bx_window *top, uint32_t time) {
  (void)top;
  if (__bx.pgrab_client)
    return;
  int rx, ry;
  pointer_root_pos(&rx, &ry);
  pointer_moved_to(root, rx, ry, key_state(), time);
}

static pgrab *find_button_grab(bx_window *src, int button, uint32_t mods) {
  /* the outermost window with a matching passive grab wins */
  bx_window *chain[256];
  int n = 0;
  for (bx_window *w = src; w && n < 256; w = w->parent)
    chain[n++] = w;
  for (int i = n - 1; i >= 0; i--)
    for (pgrab *g = pgrabs; g; g = g->next)
      if (!g->key && g->w == chain[i] && (g->detail == 0 || g->detail == button) &&
          (g->mods == 0x8000 || g->mods == (mods & 0xff)))
        return g;
  return NULL;
}

void __bx_input_button(bx_window *top, int x, int y, int button, int press, uint32_t state, uint32_t time) {
  (void)state;
  int ox, oy;
  __bx_abs_origin(top, &ox, &oy);
  int rx = ox + x, ry = oy + y;
  __bx.ptr_x = rx;
  __bx.ptr_y = ry;
  uint32_t st = key_state();   /* the state before this event */
  bx_window *src = source_at(top, rx, ry);
  pointer_moved_to(src, rx, ry, st, time);
  for (int i = 0; i < BX_MAX_CLIENTS / 32; i++)
    hint_clients[i] = 0;
  uint16_t bit = button >= 1 && button <= 5 ? (uint16_t)(BX_Button1Mask << (button - 1)) : 0;
  if (press) {
    if (!__bx.pgrab_client) {
      pgrab *g = find_button_grab(src, button, st);
      if (g) {
        __bx.pgrab_client = g->c;
        __bx.pgrab_win = g->w;
        __bx.pgrab_mask = g->mask;
        __bx.pgrab_owner_events = g->owner_events;
        __bx.pgrab_implicit = 1;
        __bx.pgrab_confine = g->confine;
        __bx.pgrab_cursor = g->cursor;
        if (g->cursor)
          g->cursor->refs++;
        __bx_host_capture(1);
      }
    }
    if (__bx.pgrab_client) {
      deliver_grabbed(BX_ButtonPress, button, src, BX_ButtonPressMask, rx, ry, st, time);
    } else {
      bx_client *got = NULL;
      bx_window *w = deliver_device(BX_ButtonPress, button, src, BX_ButtonPressMask, rx, ry, st, time, NULL, &got);
      if (w && got) {
        /* the automatic grab */
        bx_evsel *s = sel_of(w, got);
        __bx.pgrab_client = got;
        __bx.pgrab_win = w;
        __bx.pgrab_mask = s ? s->mask : 0;
        __bx.pgrab_owner_events = s && (s->mask & BX_OwnerGrabButtonMask);
        __bx.pgrab_implicit = 1;
        __bx.pgrab_confine = NULL;
        __bx.pgrab_cursor = NULL;
        __bx_host_capture(1);
      }
    }
    __bx.buttons |= bit;
  } else {
    if (__bx.pgrab_client)
      deliver_grabbed(BX_ButtonRelease, button, src, BX_ButtonReleaseMask, rx, ry, st, time);
    else
      deliver_device(BX_ButtonRelease, button, src, BX_ButtonReleaseMask, rx, ry, st, time, NULL, NULL);
    __bx.buttons &= (uint16_t)~bit;
    if (__bx.pgrab_implicit && !(__bx.buttons & 0x1f00))
      ungrab_pointer();
  }
  __bx_xkb_state(0, press ? BX_ButtonPress : BX_ButtonRelease);
}

static void input_key(bx_window *top, int keycode, int press, uint32_t state, uint32_t time);
void __bx_input_key(bx_window *top, int keycode, int press, uint32_t state, uint32_t time) {
  input_key(top, keycode, press, state, time);
  __bx_xkb_state(keycode, press ? BX_KeyPress : BX_KeyRelease);
}

static void input_key(bx_window *top, int keycode, int press, uint32_t state, uint32_t time) {
  (void)state;
  (void)top;
  if (press)
    __bx.keys_down[keycode / 8] |= (uint8_t)(1u << (keycode % 8));
  else
    __bx.keys_down[keycode / 8] &= (uint8_t)~(1u << (keycode % 8));
  for (int i = 0; i < BX_MAX_CLIENTS / 32; i++)
    hint_clients[i] = 0;
  uint32_t st = key_state();
  int rx, ry;
  pointer_root_pos(&rx, &ry);
  uint32_t mask = press ? BX_KeyPressMask : BX_KeyReleaseMask;
  int type = press ? BX_KeyPress : BX_KeyRelease;
  bx_window *pw = __bx.pointer_win ? __bx.pointer_win : root;
  if (__bx.kgrab_client) {
    bx_window *g = __bx.kgrab_win;
    if (__bx.kgrab_owner_events) {
      unsigned char ev[32];
      for (bx_window *w = pw; w; w = w->parent) {
        bx_evsel *s = sel_of(w, __bx.kgrab_client);
        if (s && (s->mask & mask)) {
          fill_pointer_event(ev, type, keycode, w, pw, rx, ry, st, time);
          __bx_event(__bx.kgrab_client, ev);
          return;
        }
        if (w->dont_propagate & mask)
          break;
      }
    }
    unsigned char ev[32];
    fill_pointer_event(ev, type, keycode, g, pw, rx, ry, st, time);
    __bx_event(__bx.kgrab_client, ev);
    return;
  }
  /* passive key grabs on the focus window's ancestors */
  bx_window *f;
  if (__bx.focus == 0)
    return;
  if (__bx.focus == 1)
    f = root;
  else
    f = __bx_lookup(__bx.focus, BX_RES_WINDOW);
  if (!f)
    return;
  /* keys typed into a Windows window belong to its X top-level: with focus
   * PointerRoot the source is that top-level (or the window under the
   * pointer inside it) */
  bx_window *src;
  if (f == root) {
    src = top && !top->destroyed ? top : root;
    if (pw != root && src != root && (pw == src || is_inferior(pw, src)))
      src = pw;
  } else {
    src = pw != root && (pw == f || is_inferior(pw, f)) ? pw : f;
  }
  if (press) {
    for (pgrab *g = pgrabs; g; g = g->next)
      if (g->key && (g->detail == 0 || g->detail == keycode) && (g->mods == 0x8000 || g->mods == (st & 0xff)) &&
          (src == g->w || is_inferior(src, g->w))) {
        __bx.kgrab_client = g->c;
        __bx.kgrab_win = g->w;
        __bx.kgrab_owner_events = g->owner_events;
        unsigned char ev[32];
        fill_pointer_event(ev, type, keycode, g->w, src, rx, ry, st, time);
        __bx_event(g->c, ev);
        return;
      }
  }
  deliver_device(type, keycode, src, mask, rx, ry, st, time, f == root ? NULL : f, NULL);
  if (!press && __bx.kgrab_client) {
    __bx.kgrab_client = NULL;
    __bx.kgrab_win = NULL;
  }
}

void __bx_input_focus(bx_window *top, int in) {
  if (!top || top->destroyed)
    return;
  if (in) {
    __bx_xkb_state(0, BX_FocusIn);   /* the locks may have changed elsewhere */
    bx_window *f = __bx.focus > 1 ? __bx_lookup(__bx.focus, BX_RES_WINDOW) : NULL;
    if (f && (f == top || is_inferior(f, top)))
      return;
    if (__bx_viewable(top))
      set_focus(top->d.r.id, 1, __bx_time(), 0);
  } else {
    bx_window *f = __bx.focus > 1 ? __bx_lookup(__bx.focus, BX_RES_WINDOW) : NULL;
    if (f && (f == top || is_inferior(f, top)))
      set_focus(1, 1, __bx_time(), 0);
  }
}

void __bx_host_moved(bx_window *top, int x, int y, int w, int h) {
  if (!top || top->destroyed)
    return;
  if (w < 1)
    w = 1;
  if (h < 1)
    h = 1;
  if (x == top->x && y == top->y && w == top->d.width && h == top->d.height)
    return;
  do_configure(top, x, y, w, h, top->bw, 0, 1, NULL);
}

void __bx_configure_top(bx_window *top, int x, int y, int w, int h) {
  do_configure(top, x, y, w, h, top->bw, 0, 0, NULL);
}

/* the window manager takes the pointer away from whoever grabbed it */
void __bx_input_cancel_grab(void) { ungrab_pointer(); }

/* a click where no BX window is, for the client that grabbed the pointer */
void __bx_input_outside_click(void) {
  if (!__bx.pgrab_client || __bx.pgrab_implicit)
    return;
  uint32_t t = __bx_time(), st = key_state();
  int rx, ry;
  pointer_root_pos(&rx, &ry);
  deliver_grabbed(BX_ButtonPress, 1, root, BX_ButtonPressMask, rx, ry, st, t);
  if (__bx.pgrab_client)
    deliver_grabbed(BX_ButtonRelease, 1, root, BX_ButtonReleaseMask, rx, ry, st | BX_Button1Mask, t);
}

void __bx_host_close(bx_window *top) {
  if (!top || top->destroyed)
    return;
  uint32_t wm_protocols = __bx_atom("WM_PROTOCOLS", 12, 0);
  uint32_t wm_delete = __bx_atom("WM_DELETE_WINDOW", 16, 0);
  bx_prop *p = __bx_prop_find(top, wm_protocols);
  int has_delete = 0;
  if (p && p->format == 32)
    for (uint32_t i = 0; i + 4 <= p->nbytes; i += 4)
      if (bx_le32(p->data + i) == wm_delete)
        has_delete = 1;
  bx_client *owner = top->d.r.owner;
  if (has_delete && owner) {
    unsigned char ev[32];
    memset(ev, 0, sizeof ev);
    ev[0] = BX_ClientMessage | 0x80;   /* as sent by a window manager */
    ev[1] = 32;
    bx_put32le(ev + 4, top->d.r.id);
    bx_put32le(ev + 8, wm_protocols);
    bx_put32le(ev + 12, wm_delete);
    bx_put32le(ev + 16, __bx_time());
    __bx_event(owner, ev);
    return;
  }
  if (owner)
    __bx_kill_client(owner);
  else
    __bx_window_destroy(top, 1);
}

void __bx_mapping_notify(int request, int first, int count) {
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_MappingNotify;
  if (request == 1)
    __bx_xkb_map_changed();
  ev[4] = (unsigned char)request;
  ev[5] = (unsigned char)first;
  ev[6] = (unsigned char)count;
  for (int i = 1; i < BX_MAX_CLIENTS; i++)
    if (__bx.clients[i] && __bx.clients[i]->state == 1)
      __bx_event(__bx.clients[i], ev);
}

/* a client is going: its selections on other clients' windows and its grabs */
void __bx_window_client_gone(bx_client *c) {
  if (__bx.pgrab_client == c)
    ungrab_pointer();
  if (__bx.kgrab_client == c) {
    __bx.kgrab_client = NULL;
    __bx.kgrab_win = NULL;
  }
  for (pgrab **pp = &pgrabs; *pp;) {
    pgrab *g = *pp;
    if (g->c == c) {
      *pp = g->next;
      if (g->cursor)
        __bx_cursor_unref(g->cursor);
      free(g);
    } else {
      pp = &g->next;
    }
  }
  /* event selections on every window: preorder walk by parent links */
  bx_window *w = root;
  while (w) {
    for (bx_evsel **pp = &w->sel; *pp;) {
      if ((*pp)->c == c) {
        bx_evsel *s = *pp;
        *pp = s->next;
        free(s);
      } else {
        pp = &(*pp)->next;
      }
    }
    if (w->first) {
      w = w->first;
      continue;
    }
    while (w && w != root && !w->next)
      w = w->parent;
    w = (w && w != root) ? w->next : NULL;
  }
}
