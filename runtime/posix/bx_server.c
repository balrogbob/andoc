/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_server.c - BX: the server thread, clients, connection setup, the request
 * dispatcher, replies/errors/events, the resource table and the small
 * requests that need no other module (keyboard/pointer control, hosts,
 * close-down mode, ...). */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

bx_server __bx;

#define BX_VENDOR "BX (AndoC)"
#define BX_RELEASE 10000u       /* BX-1 */
#define BX_MAX_REQ 65535u       /* in 4-byte units, without BIG-REQUESTS */
#define BX_MAX_BIG (4u << 20)   /* with BIG-REQUESTS */

/* ---- time ---- */

uint32_t __bx_time(void) {
  uint32_t t = (uint32_t)GetTickCount64();
  if (t == 0)
    t = 1;   /* 0 means CurrentTime */
  __bx.last_time = t;
  return t;
}

/* ---- resource table: open addressing on the id ---- */

static bx_res **rtab;
static size_t rcap, rused, rtomb;
#define RES_TOMB ((bx_res *)1)

static size_t rhash(uint32_t id) {
  uint32_t h = id * 2654435761u;
  return (size_t)(h ^ (h >> 15));
}

static int rgrow(void) {
  size_t ncap = rcap ? rcap * 2 : 1024;
  if (rused * 2 < rcap)
    ncap = rcap;   /* only tombstones: rehash at the same size */
  bx_res **n = calloc(ncap, sizeof *n);
  if (!n)
    return -1;
  for (size_t i = 0; i < rcap; i++) {
    bx_res *e = rtab[i];
    if (!e || e == RES_TOMB)
      continue;
    size_t j = rhash(e->id) & (ncap - 1);
    while (n[j])
      j = (j + 1) & (ncap - 1);
    n[j] = e;
  }
  free(rtab);
  rtab = n;
  rcap = ncap;
  rtomb = 0;
  return 0;
}

bx_res *__bx_lookup_any(uint32_t id) {
  if (!rcap || id == 0)
    return NULL;
  size_t j = rhash(id) & (rcap - 1);
  for (;;) {
    bx_res *e = rtab[j];
    if (!e)
      return NULL;
    if (e != RES_TOMB && e->id == id)
      return e;
    j = (j + 1) & (rcap - 1);
  }
}

void *__bx_lookup(uint32_t id, int type) {
  bx_res *r = __bx_lookup_any(id);
  return r && r->type == type ? r : NULL;
}

int __bx_add(bx_res *r) {
  if ((rused + rtomb + 1) * 2 > rcap && rgrow() < 0)
    return -1;
  size_t j = rhash(r->id) & (rcap - 1);
  while (rtab[j] && rtab[j] != RES_TOMB)
    j = (j + 1) & (rcap - 1);
  if (rtab[j] == RES_TOMB)
    rtomb--;
  rtab[j] = r;
  rused++;
  if (r->owner)
    r->owner->nres++;
  return 0;
}

void __bx_remove(uint32_t id) {
  if (!rcap)
    return;
  size_t j = rhash(id) & (rcap - 1);
  for (;;) {
    bx_res *e = rtab[j];
    if (!e)
      return;
    if (e != RES_TOMB && e->id == id) {
      if (e->owner)
        e->owner->nres--;
      rtab[j] = RES_TOMB;
      rused--;
      rtomb++;
      return;
    }
    j = (j + 1) & (rcap - 1);
  }
}

void __bx_each_resource(void (*fn)(bx_res *r, void *arg), void *arg) {
  for (size_t i = 0; i < rcap; i++)
    if (rtab[i] && rtab[i] != RES_TOMB)
      fn(rtab[i], arg);
}

int __bx_id_ok(bx_client *c, uint32_t id) {
  if ((id & ~c->mask) != c->base || id == 0)
    return 0;
  return __bx_lookup_any(id) == NULL;
}

/* frees one resource as if by its Free request (no reply) */
static void free_res(bx_res *r) {
  switch (r->type) {
  case BX_RES_WINDOW:
    __bx_window_destroy((bx_window *)r, 1);
    break;
  case BX_RES_PIXMAP:
    __bx_remove(r->id);
    r->owner = NULL;
    __bx_pixmap_unref((bx_pixmap *)r);
    break;
  case BX_RES_GC:
    __bx_remove(r->id);
    __bx_gc_free((bx_gc *)r);
    break;
  case BX_RES_CURSOR:
    __bx_remove(r->id);
    r->owner = NULL;
    __bx_cursor_unref((bx_cursor *)r);
    break;
  case BX_RES_FONT:
    __bx_remove(r->id);
    r->owner = NULL;
    __bx_font_unref((bx_font *)r);
    break;
  case BX_RES_COLORMAP:
    __bx_remove(r->id);
    free(r);
    break;
  default:
    if (r->type >= BX_RES_EXT)
      __bx_xres_free((bx_xres *)r);
    break;
  }
}

void __bx_free_client_resources(bx_client *c) {
  /* windows first, top-down (destroying a window frees its subtree) */
  for (int pass = 0; pass < 2 && c->nres > 0; pass++) {
    for (size_t i = 0; i < rcap && c->nres > 0; i++) {
      bx_res *e = rtab[i];
      if (!e || e == RES_TOMB || e->owner != c)
        continue;
      if (pass == 0 && e->type != BX_RES_WINDOW)
        continue;
      if (e->type == BX_RES_WINDOW) {
        /* only destroy windows whose parent is not also going away */
        bx_window *w = (bx_window *)e;
        bx_window *p = w->parent;
        while (p && p->d.r.owner != c)
          p = p->parent;
        if (p)
          continue;
      }
      free_res(e);   /* leaves tombstones only: the table does not move */
    }
  }
}

/* ---- output ---- */

static int out_reserve(bx_client *c, size_t n) {
  if (c->outlen + n <= c->outcap)
    return 0;
  size_t nc = c->outcap ? c->outcap : 4096;
  while (nc < c->outlen + n)
    nc *= 2;
  unsigned char *p = realloc(c->out, nc);
  if (!p)
    return -1;
  c->out = p;
  c->outcap = nc;
  return 0;
}

void __bx_send(bx_client *c, const void *p, size_t n) {
  if (c->gone || out_reserve(c, n) < 0)
    return;
  memcpy(c->out + c->outlen, p, n);
  c->outlen += n;
  if (c->outlen > (1u << 20))
    __bx_flush_all();
}

unsigned char *__bx_reply(bx_client *c, size_t extra) {
  static unsigned char dummy[64];
  extra = (extra + 3) & ~(size_t)3;
  if (c->gone || out_reserve(c, 32 + extra) < 0)
    return NULL;
  unsigned char *p = c->out + c->outlen;
  memset(p, 0, 32 + extra);
  p[0] = 1;
  bx_wr16(c, p + 2, c->seq);
  bx_wr32(c, p + 4, (uint32_t)(extra / 4));
  c->outlen += 32 + extra;
  (void)dummy;
  return p;
}

void __bx_error(bx_client *c, int code, uint32_t bad, uint8_t major, uint16_t minor) {
  unsigned char e[32];
  memset(e, 0, sizeof e);
  e[0] = 0;
  e[1] = (unsigned char)code;
  bx_wr16(c, e + 2, c->seq);
  bx_wr32(c, e + 4, bad);
  bx_wr16(c, e + 8, minor);
  e[10] = major;
  __bx_send(c, e, 32);
}

/* Field widths after the first 4 bytes of each core event ('1' skips a byte,
 * '2' and '4' swap). */
static const char *const ev_layout[35] = {
  [BX_KeyPress] = "4444222221", [BX_KeyRelease] = "4444222221", [BX_ButtonPress] = "4444222221",
  [BX_ButtonRelease] = "4444222221", [BX_MotionNotify] = "4444222221", [BX_EnterNotify] = "4444222221",
  [BX_LeaveNotify] = "4444222221", [BX_FocusIn] = "4", [BX_FocusOut] = "4", [BX_Expose] = "422222",
  [BX_GraphicsExpose] = "4222222", [BX_NoExpose] = "42", [BX_VisibilityNotify] = "4",
  [BX_CreateNotify] = "4422222", [BX_DestroyNotify] = "44", [BX_UnmapNotify] = "44", [BX_MapNotify] = "44",
  [BX_MapRequest] = "44", [BX_ReparentNotify] = "44422", [BX_ConfigureNotify] = "44422222",
  [BX_ConfigureRequest] = "444222222", [BX_GravityNotify] = "4422", [BX_ResizeRequest] = "422",
  [BX_CirculateNotify] = "444", [BX_CirculateRequest] = "444", [BX_PropertyNotify] = "444",
  [BX_SelectionClear] = "444", [BX_SelectionRequest] = "444444", [BX_SelectionNotify] = "44444",
  [BX_ColormapNotify] = "44", [BX_ClientMessage] = "44", [BX_MappingNotify] = "",
};

static void swap2(unsigned char *p) {
  unsigned char t = p[0];
  p[0] = p[1];
  p[1] = t;
}
static void swap4(unsigned char *p) {
  unsigned char t = p[0];
  p[0] = p[3];
  p[3] = t;
  t = p[1];
  p[1] = p[2];
  p[2] = t;
}

void __bx_swap_event(unsigned char *ev) {
  int type = ev[0] & 0x7f;
  const char *l = type >= 35 ? __bx_ext_event_layout(ev) : ev_layout[type];
  if (type == BX_KeymapNotify || !l)
    return;
  int off = 4;
  for (; *l && off < 32; l++) {
    int w = *l - '0';
    if (w == 2)
      swap2(ev + off);
    else if (w == 4)
      swap4(ev + off);
    off += w;
  }
  if (type == BX_ClientMessage) {
    if (ev[1] == 16)
      for (int i = 12; i < 32; i += 2)
        swap2(ev + i);
    else if (ev[1] == 32)
      for (int i = 12; i < 32; i += 4)
        swap4(ev + i);
  }
}

void __bx_event(bx_client *c, const unsigned char *ev) {
  unsigned char e[32];
  if (!c || c->gone || c->state != 1)
    return;
  if (__bx_key_repeat && ev[0] == BX_KeyRelease && __bx_xkb_skips_release(c))
    return;
  memcpy(e, ev, 32);
  if ((e[0] & 0x7f) != BX_KeymapNotify) {
    e[2] = (unsigned char)c->seq;
    e[3] = (unsigned char)(c->seq >> 8);
  }
  if (c->swap) {
    __bx_swap_event(e);
    if ((e[0] & 0x7f) != BX_KeymapNotify)
      swap2(e + 2);
  }
  __bx_send(c, e, 32);
}

/* ---- clients ---- */

static void client_free(bx_client *c) {
  free(c->in);
  free(c->out);
  free(c);
}

void __bx_kill_client(bx_client *c) {
  if (!c || c->state == 2)
    return;
  int was_running = c->state == 1;
  c->state = 2;
  if (__bx.grab_client == c->index)
    __bx.grab_client = 0;
  if (was_running) {
    __bx_selection_client_gone(c);
    __bx_window_client_gone(c);
    __bx_ext_client_gone(c);
    if (c->closedown == 0)
      __bx_free_client_resources(c);
  }
  c->gone = 1;
}

/* the client's connection is finished: release everything */
static void client_reap(bx_client *c) {
  if (c->state != 2)
    __bx_kill_client(c);
  if (c->outlen && c->ch)
    __bx_chan_put(c->ch, c->out, c->outlen);
  c->outlen = 0;
  if (c->ch)
    __bx_chan_close(c->ch);
  c->ch = NULL;
  if (c->nres > 0 && c->closedown != 0)
    return;   /* RetainPermanent/RetainTemporary: resources stay, the slot is kept */
  if (c->nres > 0)
    __bx_free_client_resources(c);
  __bx.clients[c->index] = NULL;
  __bx.nclients--;
  client_free(c);
}

static bx_client *client_new(bx_chan *ch) {
  int idx = 0;
  for (int i = 1; i < BX_MAX_CLIENTS; i++)
    if (!__bx.clients[i]) {
      idx = i;
      break;
    }
  if (!idx)
    return NULL;
  bx_client *c = calloc(1, sizeof *c);
  if (!c)
    return NULL;
  c->index = idx;
  c->base = (uint32_t)idx << BX_CLIENT_SHIFT;
  c->mask = BX_CLIENT_MASK;
  c->ch = ch;
  __bx.clients[idx] = c;
  __bx.nclients++;
  return c;
}

void __bx_flush_all(void) {
  for (int i = 1; i < BX_MAX_CLIENTS; i++) {
    bx_client *c = __bx.clients[i];
    if (!c || !c->outlen || !c->ch)
      continue;
    if (__bx_chan_put(c->ch, c->out, c->outlen) < 0) {
      c->outlen = 0;
      __bx_kill_client(c);
      continue;
    }
    c->outlen = 0;
    if (c->outcap > (4u << 20)) {
      free(c->out);
      c->out = NULL;
      c->outcap = 0;
    }
  }
}

/* ---- connection setup ---- */

static void setup_failed(bx_client *c, const char *why) {
  size_t n = strlen(why);
  size_t pn = (n + 3) & ~(size_t)3;
  unsigned char *p = calloc(1, 8 + pn);
  if (!p)
    return;
  p[0] = 0;
  p[1] = (unsigned char)n;
  bx_wr16(c, p + 2, 11);
  bx_wr16(c, p + 4, 0);
  bx_wr16(c, p + 6, (uint32_t)(pn / 4));
  memcpy(p + 8, why, n);
  __bx_send(c, p, 8 + pn);
  free(p);
}

static void setup_reply(bx_client *c) {
  static const struct {
    uint8_t depth, bpp, pad;
  } formats[] = {{1, 1, 32}, {4, 8, 32}, {8, 8, 32}, {24, 32, 32}, {32, 32, 32}};
  size_t vlen = sizeof BX_VENDOR - 1;
  size_t vpad = (vlen + 3) & ~(size_t)3;
  /* screen: 40 + depths 24 and 32 (8 + 24 each) + depths 1, 4 and 8 (8 each) */
  size_t screen = 40 + 32 + 32 + 3 * 8;
  size_t total = 8 + 32 + vpad + 8 * (sizeof formats / sizeof formats[0]) + screen;
  unsigned char *p = calloc(1, total);
  if (!p) {
    __bx_kill_client(c);
    return;
  }
  p[0] = 1;
  bx_wr16(c, p + 2, 11);
  bx_wr16(c, p + 4, 0);
  bx_wr16(c, p + 6, (uint32_t)((total - 8) / 4));
  bx_wr32(c, p + 8, BX_RELEASE);
  bx_wr32(c, p + 12, c->base);
  bx_wr32(c, p + 16, c->mask);
  bx_wr32(c, p + 20, 0);   /* motion buffer size */
  bx_wr16(c, p + 24, (uint32_t)vlen);
  bx_wr16(c, p + 26, BX_MAX_REQ);
  p[28] = 1;   /* screens */
  p[29] = (unsigned char)(sizeof formats / sizeof formats[0]);
  p[30] = 0;   /* image byte order LSBFirst */
  p[31] = 0;   /* bitmap bit order LSBFirst */
  p[32] = 32;  /* bitmap scanline unit */
  p[33] = 32;  /* bitmap scanline pad */
  p[34] = 8;
  p[35] = 255;
  memcpy(p + 40, BX_VENDOR, vlen);
  unsigned char *q = p + 40 + vpad;
  for (size_t i = 0; i < sizeof formats / sizeof formats[0]; i++, q += 8) {
    q[0] = formats[i].depth;
    q[1] = formats[i].bpp;
    q[2] = formats[i].pad;
  }
  bx_window *root = __bx.root;
  uint32_t masks = 0;
  for (bx_evsel *s = root->sel; s; s = s->next)
    masks |= s->mask;
  bx_wr32(c, q + 0, root->d.r.id);
  bx_wr32(c, q + 4, __bx.default_cmap);
  bx_wr32(c, q + 8, 0xffffff);
  bx_wr32(c, q + 12, 0);
  bx_wr32(c, q + 16, masks);
  bx_wr16(c, q + 20, (uint32_t)root->d.width);
  bx_wr16(c, q + 22, (uint32_t)root->d.height);
  bx_wr16(c, q + 24, (uint32_t)__bx.mmw);
  bx_wr16(c, q + 26, (uint32_t)__bx.mmh);
  bx_wr16(c, q + 28, 1);
  bx_wr16(c, q + 30, 1);
  bx_wr32(c, q + 32, __bx.root_visual);
  q[36] = 0;   /* backing stores: Never */
  q[37] = 0;   /* save unders */
  q[38] = 24;
  q[39] = 5;   /* allowed depths */
  q += 40;
  static const struct {
    uint8_t depth;
    int nvis;
  } depths[5] = {{24, 1}, {1, 0}, {4, 0}, {8, 0}, {32, 1}};
  for (int d = 0; d < 5; d++) {
    q[0] = depths[d].depth;
    bx_wr16(c, q + 2, (uint32_t)depths[d].nvis);
    q += 8;
    if (depths[d].nvis) {
      bx_wr32(c, q + 0, depths[d].depth == 24 ? __bx.root_visual : __bx.argb_visual);
      q[4] = 4;   /* TrueColor */
      q[5] = 8;
      bx_wr16(c, q + 6, 256);
      bx_wr32(c, q + 8, 0xff0000);
      bx_wr32(c, q + 12, 0xff00);
      bx_wr32(c, q + 16, 0xff);
      q += 24;
    }
  }
  __bx_send(c, p, total);
  free(p);
}

/* returns bytes consumed, 0 when more input is needed */
static size_t do_setup(bx_client *c, const unsigned char *p, size_t n) {
  if (n < 12)
    return 0;
  if (p[0] != 'l' && p[0] != 'B') {
    c->swap = 0;
    setup_failed(c, "bad byte order");
    __bx_kill_client(c);
    return n;
  }
  c->swap = p[0] == 'B';
  uint32_t major = bx_rd16(c, p + 2);
  uint32_t nlen = bx_rd16(c, p + 6), dlen = bx_rd16(c, p + 8);
  size_t need = 12 + ((nlen + 3) & ~3u) + ((dlen + 3) & ~3u);
  if (n < need)
    return 0;
  if (major != 11) {
    setup_failed(c, "unsupported protocol version");
    __bx_kill_client(c);
    return need;
  }
  /* authorization data is accepted whatever it is: the server is private to
   * this process */
  c->state = 1;
  setup_reply(c);
  return need;
}

/* ---- dispatch ---- */

static int req_nop(bx_req *r, uint32_t *bad) {
  (void)r;
  (void)bad;
  return 0;
}

/* misc requests */
static int req_GrabServer(bx_req *r, uint32_t *bad) {
  (void)bad;
  __bx.grab_client = r->c->index;
  return 0;
}
static int req_UngrabServer(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (__bx.grab_client == r->c->index)
    __bx.grab_client = 0;
  return 0;
}

static int req_GetKeyboardMapping(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  int first = R8(r, 4), count = R8(r, 5);
  if (first < 8) {
    *bad = (uint32_t)first;
    return BX_BadValue;
  }
  if (first + count - 1 > 255) {
    *bad = (uint32_t)count;
    return BX_BadValue;
  }
  int per = 0;
  uint32_t *syms = NULL;
  if (__bx_keymap_get(first, count, &per, &syms) < 0)
    return BX_BadAlloc;
  unsigned char *p = __bx_reply(r->c, (size_t)count * per * 4);
  if (p) {
    p[1] = (unsigned char)per;
    for (int i = 0; i < count * per; i++)
      bx_wr32(r->c, p + 32 + 4 * i, syms[i]);
  }
  free(syms);
  return 0;
}

static int req_ChangeKeyboardMapping(bx_req *r, uint32_t *bad) {
  /* the mapping follows the Windows keyboard layout: changes are refused */
  (void)bad;
  if (r->len < 8)
    return BX_BadLength;
  return BX_BadAccess;
}

static int req_GetModifierMapping(bx_req *r, uint32_t *bad) {
  (void)bad;
  uint8_t map[8][4];
  __bx_modmap_get(map);
  unsigned char *p = __bx_reply(r->c, 32);
  if (p) {
    p[1] = 4;
    memcpy(p + 32, map, 32);
  }
  return 0;
}

static int req_SetModifierMapping(bx_req *r, uint32_t *bad) {
  (void)bad;
  int per = R8(r, 1);
  if (r->len != 4 + (size_t)per * 8)
    return BX_BadLength;
  unsigned char *p = __bx_reply(r->c, 0);
  if (p)
    p[1] = 2;   /* Failed: the modifiers follow Windows */
  return 0;
}

static int req_GetPointerMapping(bx_req *r, uint32_t *bad) {
  (void)bad;
  unsigned char *p = __bx_reply(r->c, 8);
  if (p) {
    p[1] = 7;
    for (int i = 0; i < 7; i++)
      p[32 + i] = (unsigned char)(i + 1);
  }
  return 0;
}

static int req_SetPointerMapping(bx_req *r, uint32_t *bad) {
  (void)bad;
  int n = R8(r, 1);
  if (r->len != ((4 + (size_t)n + 3) & ~(size_t)3))
    return BX_BadLength;
  if (n != 7) {
    *bad = (uint32_t)n;
    return BX_BadValue;
  }
  unsigned char *p = __bx_reply(r->c, 0);
  if (p)
    p[1] = 0;   /* Success (the mapping itself is not applied) */
  return 0;
}

static struct {
  int click, bell_percent, bell_pitch, bell_duration, led_mask, repeat;
  int accel_num, accel_den, threshold;
  int ss_timeout, ss_interval, ss_blank, ss_expose;
  int access_enabled;
} misc = {0, 50, 400, 100, 0, 1, 2, 1, 4, 600, 600, 1, 1, 0};

static int req_ChangeKeyboardControl(bx_req *r, uint32_t *bad) {
  if (r->len < 8)
    return BX_BadLength;
  uint32_t mask = R32(r, 4);
  size_t n = 0;
  for (uint32_t m = mask & 0xff; m; m &= m - 1)
    n++;
  if (mask & ~0xffu) {
    *bad = mask;
    return BX_BadValue;
  }
  if (r->len != 8 + 4 * n)
    return BX_BadLength;
  const unsigned char *v = r->p + 8;
  for (int bit = 0; bit < 8; bit++) {
    if (!(mask & (1u << bit)))
      continue;
    int32_t val = (int32_t)bx_rd32(r->c, v);
    v += 4;
    switch (bit) {
    case 0: misc.click = val; break;
    case 1:
      if (val < -1 || val > 100) {
        *bad = (uint32_t)val;
        return BX_BadValue;
      }
      misc.bell_percent = val < 0 ? 50 : val;
      break;
    case 2: misc.bell_pitch = val < 0 ? 400 : val; break;
    case 3: misc.bell_duration = val < 0 ? 100 : val; break;
    case 7:
      if (val < 0 || val > 2) {
        *bad = (uint32_t)val;
        return BX_BadValue;
      }
      misc.repeat = val != 0;
      break;
    default: break;
    }
  }
  return 0;
}

static int req_GetKeyboardControl(bx_req *r, uint32_t *bad) {
  (void)bad;
  unsigned char *p = __bx_reply(r->c, 20);
  if (p) {
    p[1] = (unsigned char)misc.repeat;
    bx_wr32(r->c, p + 8, (uint32_t)misc.led_mask);
    p[12] = (unsigned char)misc.click;
    p[13] = (unsigned char)misc.bell_percent;
    bx_wr16(r->c, p + 14, (uint32_t)misc.bell_pitch);
    bx_wr16(r->c, p + 16, (uint32_t)misc.bell_duration);
    memset(p + 20, 0xff, 32);   /* every key repeats */
  }
  return 0;
}

static int req_Bell(bx_req *r, uint32_t *bad) {
  int8_t pc = (int8_t)R8(r, 1);
  if (pc < -100 || pc > 100) {
    *bad = (uint32_t)(int)pc;
    return BX_BadValue;
  }
  __bx_host_bell(pc);
  return 0;
}

static int req_ChangePointerControl(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  int16_t num = (int16_t)R16(r, 4), den = (int16_t)R16(r, 6), th = (int16_t)R16(r, 8);
  if (R8(r, 10) > 1 || R8(r, 11) > 1) {
    *bad = R8(r, 10) > 1 ? R8(r, 10) : R8(r, 11);
    return BX_BadValue;
  }
  if (R8(r, 10)) {
    if (num < -1 || den == 0 || den < -1) {
      *bad = (uint32_t)(den == 0 ? 0 : num);
      return BX_BadValue;
    }
    misc.accel_num = num < 0 ? 2 : num;
    misc.accel_den = den < 0 ? 1 : den;
  }
  if (R8(r, 11)) {
    if (th < -1) {
      *bad = (uint32_t)(int)th;
      return BX_BadValue;
    }
    misc.threshold = th < 0 ? 4 : th;
  }
  return 0;
}

static int req_GetPointerControl(bx_req *r, uint32_t *bad) {
  (void)bad;
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)misc.accel_num);
    bx_wr16(r->c, p + 10, (uint32_t)misc.accel_den);
    bx_wr16(r->c, p + 12, (uint32_t)misc.threshold);
  }
  return 0;
}

static int req_SetScreenSaver(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  int16_t to = (int16_t)R16(r, 4), iv = (int16_t)R16(r, 6);
  int pb = R8(r, 8), ae = R8(r, 9);
  if (to < -1) {
    *bad = (uint32_t)(int)to;
    return BX_BadValue;
  }
  if (iv < -1) {
    *bad = (uint32_t)(int)iv;
    return BX_BadValue;
  }
  if (pb > 2) {
    *bad = (uint32_t)pb;
    return BX_BadValue;
  }
  if (ae > 2) {
    *bad = (uint32_t)ae;
    return BX_BadValue;
  }
  misc.ss_timeout = to < 0 ? 600 : to;
  misc.ss_interval = iv < 0 ? 600 : iv;
  if (pb != 2)
    misc.ss_blank = pb;
  if (ae != 2)
    misc.ss_expose = ae;
  return 0;
}

static int req_GetScreenSaver(bx_req *r, uint32_t *bad) {
  (void)bad;
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)misc.ss_timeout);
    bx_wr16(r->c, p + 10, (uint32_t)misc.ss_interval);
    p[12] = (unsigned char)misc.ss_blank;
    p[13] = (unsigned char)misc.ss_expose;
  }
  return 0;
}

static int req_ForceScreenSaver(bx_req *r, uint32_t *bad) {
  if (r->len != 4)
    return BX_BadLength;
  if (R8(r, 1) > 1) {
    *bad = R8(r, 1);
    return BX_BadValue;
  }
  return 0;
}

static int req_ChangeHosts(bx_req *r, uint32_t *bad) {
  if (r->len < 8)
    return BX_BadLength;
  if (R8(r, 1) > 1) {
    *bad = R8(r, 1);
    return BX_BadValue;
  }
  size_t n = R16(r, 6);
  if (r->len != ((8 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  return 0;   /* there is no network access to control */
}

static int req_ListHosts(bx_req *r, uint32_t *bad) {
  (void)bad;
  unsigned char *p = __bx_reply(r->c, 0);
  if (p)
    p[1] = (unsigned char)misc.access_enabled;
  return 0;
}

static int req_SetAccessControl(bx_req *r, uint32_t *bad) {
  if (R8(r, 1) > 1) {
    *bad = R8(r, 1);
    return BX_BadValue;
  }
  misc.access_enabled = R8(r, 1);
  return 0;
}

static int req_SetCloseDownMode(bx_req *r, uint32_t *bad) {
  if (R8(r, 1) > 2) {
    *bad = R8(r, 1);
    return BX_BadValue;
  }
  r->c->closedown = R8(r, 1);
  return 0;
}

static int req_KillClient(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (id == 0) {
    /* AllTemporary: free resources of clients that ended in RetainTemporary */
    for (int i = 1; i < BX_MAX_CLIENTS; i++) {
      bx_client *k = __bx.clients[i];
      if (k && k->state == 2 && k->closedown == 2) {
        k->closedown = 0;
        __bx_free_client_resources(k);
        if (!k->ch) {
          __bx.clients[i] = NULL;
          __bx.nclients--;
          client_free(k);
        }
      }
    }
    return 0;
  }
  bx_res *res = __bx_lookup_any(id);
  int idx = (int)(id >> BX_CLIENT_SHIFT);
  bx_client *k = idx > 0 && idx < BX_MAX_CLIENTS ? __bx.clients[idx] : NULL;
  if (!res || !k) {
    *bad = id;
    return BX_BadValue;
  }
  if (k->state == 2) {
    k->closedown = 0;
    __bx_free_client_resources(k);
    if (!k->ch) {
      __bx.clients[idx] = NULL;
      __bx.nclients--;
      client_free(k);
    }
  } else {
    __bx_kill_client(k);
  }
  return 0;
}

static int req_QueryKeymap(bx_req *r, uint32_t *bad) {
  (void)bad;
  unsigned char *p = __bx_reply(r->c, 8);
  if (p)
    memcpy(p + 8, __bx.keys_down, 32);
  return 0;
}

static const bx_handler handlers[128] = {
  [1] = __bx_CreateWindow, [2] = __bx_ChangeWindowAttributes, [3] = __bx_GetWindowAttributes,
  [4] = __bx_DestroyWindow, [5] = __bx_DestroySubwindows, [6] = __bx_ChangeSaveSet,
  [7] = __bx_ReparentWindow, [8] = __bx_MapWindow, [9] = __bx_MapSubwindows, [10] = __bx_UnmapWindow,
  [11] = __bx_UnmapSubwindows, [12] = __bx_ConfigureWindow, [13] = __bx_CirculateWindow,
  [14] = __bx_GetGeometry, [15] = __bx_QueryTree, [16] = __bx_InternAtom, [17] = __bx_GetAtomName,
  [18] = __bx_ChangeProperty, [19] = __bx_DeleteProperty, [20] = __bx_GetProperty,
  [21] = __bx_ListProperties, [22] = __bx_SetSelectionOwner, [23] = __bx_GetSelectionOwner,
  [24] = __bx_ConvertSelection, [25] = __bx_SendEvent, [26] = __bx_GrabPointer, [27] = __bx_UngrabPointer,
  [28] = __bx_GrabButton, [29] = __bx_UngrabButton, [30] = __bx_ChangeActivePointerGrab,
  [31] = __bx_GrabKeyboard, [32] = __bx_UngrabKeyboard, [33] = __bx_GrabKey, [34] = __bx_UngrabKey,
  [35] = __bx_AllowEvents, [36] = req_GrabServer, [37] = req_UngrabServer, [38] = __bx_QueryPointer,
  [39] = __bx_GetMotionEvents, [40] = __bx_TranslateCoordinates, [41] = __bx_WarpPointer,
  [42] = __bx_SetInputFocus, [43] = __bx_GetInputFocus, [44] = req_QueryKeymap, [45] = __bx_OpenFont,
  [46] = __bx_CloseFont, [47] = __bx_QueryFont, [48] = __bx_QueryTextExtents, [49] = __bx_ListFonts,
  [50] = __bx_ListFontsWithInfo, [51] = __bx_SetFontPath, [52] = __bx_GetFontPath,
  [53] = __bx_CreatePixmap, [54] = __bx_FreePixmap, [55] = __bx_CreateGC, [56] = __bx_ChangeGC,
  [57] = __bx_CopyGC, [58] = __bx_SetDashes, [59] = __bx_SetClipRectangles, [60] = __bx_FreeGC,
  [61] = __bx_ClearArea, [62] = __bx_CopyArea, [63] = __bx_CopyPlane, [64] = __bx_PolyPoint,
  [65] = __bx_PolyLine, [66] = __bx_PolySegment, [67] = __bx_PolyRectangle, [68] = __bx_PolyArc,
  [69] = __bx_FillPoly, [70] = __bx_PolyFillRectangle, [71] = __bx_PolyFillArc, [72] = __bx_PutImage,
  [73] = __bx_GetImage, [74] = __bx_PolyText, [75] = __bx_PolyText, [76] = __bx_ImageText,
  [77] = __bx_ImageText, [78] = __bx_CreateColormap, [79] = __bx_FreeColormap,
  [80] = __bx_CopyColormapAndFree, [81] = __bx_InstallColormap, [82] = __bx_UninstallColormap,
  [83] = __bx_ListInstalledColormaps, [84] = __bx_AllocColor, [85] = __bx_AllocNamedColor,
  [86] = __bx_AllocColorCells, [87] = __bx_AllocColorPlanes, [88] = __bx_FreeColors,
  [89] = __bx_StoreColors, [90] = __bx_StoreNamedColor, [91] = __bx_QueryColors, [92] = __bx_LookupColor,
  [93] = __bx_CreateCursor, [94] = __bx_CreateGlyphCursor, [95] = __bx_FreeCursor,
  [96] = __bx_RecolorCursor, [97] = __bx_QueryBestSize, [98] = __bx_QueryExtension,
  [99] = __bx_ListExtensions, [100] = req_ChangeKeyboardMapping, [101] = req_GetKeyboardMapping,
  [102] = req_ChangeKeyboardControl, [103] = req_GetKeyboardControl, [104] = req_Bell,
  [105] = req_ChangePointerControl, [106] = req_GetPointerControl, [107] = req_SetScreenSaver,
  [108] = req_GetScreenSaver, [109] = req_ChangeHosts, [110] = req_ListHosts,
  [111] = req_SetAccessControl, [112] = req_SetCloseDownMode, [113] = req_KillClient,
  [114] = __bx_RotateProperties, [115] = req_ForceScreenSaver, [116] = req_SetPointerMapping,
  [117] = req_GetPointerMapping, [118] = req_SetModifierMapping, [119] = req_GetModifierMapping,
  [127] = req_nop,
};

static int in_request;   /* a handler is running: its client's buffer is in use */

/* Processes complete requests from c's buffer, up to a budget of bytes.
 * Returns 1 if requests remain. */
static int serve_client(bx_client *c, size_t budget) {
  size_t pos = 0, done = 0;
  int more = 0;
  while (c->state != 2 && pos < c->inlen) {
    const unsigned char *p = c->in + pos;
    size_t avail = c->inlen - pos;
    if (c->state == 0) {
      size_t k = do_setup(c, p, avail);
      if (!k)
        break;
      pos += k;
      continue;
    }
    if (c->waiting || (__bx.grab_client && __bx.grab_client != c->index))
      break;
    if (avail < 4)
      break;
    size_t units = bx_rd16(c, p + 2), hdr = 4;
    if (units == 0) {
      if (!c->big) {
        c->seq++;
        __bx_error(c, BX_BadLength, 0, p[0], 0);
        __bx_kill_client(c);
        break;
      }
      if (avail < 8)
        break;
      units = bx_rd32(c, p + 4);
      hdr = 8;
      if (units < 2 || units > BX_MAX_BIG) {
        c->seq++;
        __bx_error(c, BX_BadLength, 0, p[0], 0);
        __bx_kill_client(c);
        break;
      }
    }
    size_t len = units * 4;
    if (avail < len)
      break;
    c->seq++;
    bx_req rq;
    rq.c = c;
    rq.op = p[0];
    rq.data = p[1];
    rq.hdr = hdr;
    unsigned char *tmp = NULL;
    if (hdr == 8) {
      /* present the request without the extra length word: the handlers see
       * the usual layout (fields after byte 4 move 4 bytes up) */
      tmp = malloc(len - 4);
      if (!tmp) {
        __bx_error(c, BX_BadAlloc, 0, p[0], 0);
        pos += len;
        continue;
      }
      memcpy(tmp, p, 4);
      memcpy(tmp + 4, p + 8, len - 8);
      rq.p = tmp;
      rq.len = len - 4;
    } else {
      rq.p = p;
      rq.len = len;
    }
    uint32_t bad = 0;
    int err;
    in_request = 1;
    if (rq.op >= 128)
      err = __bx_Extension(&rq, &bad);
    else if (handlers[rq.op])
      err = handlers[rq.op](&rq, &bad);
    else
      err = BX_BadRequest;
    in_request = 0;
    if (err)
      __bx_error(c, err, bad, rq.op, rq.op >= 128 ? rq.data : 0);
    free(tmp);
    pos += len;
    done += len;
    if (done >= budget) {
      more = 1;
      break;
    }
  }
  if (pos) {
    memmove(c->in, c->in + pos, c->inlen - pos);
    c->inlen -= pos;
  }
  if (c->incap > (8u << 20) && c->inlen < (1u << 20)) {
    unsigned char *n = realloc(c->in, c->inlen ? c->inlen : 1);
    if (n) {
      c->in = n;
      c->incap = c->inlen ? c->inlen : 1;
    }
  }
  return more && c->state != 2;
}

/* one pass over every client; returns 1 if some client still has work */
static int serve_pass(void) {
  int more = 0;
  for (int i = 1; i < BX_MAX_CLIENTS; i++) {
    bx_client *c = __bx.clients[i];
    if (!c || !c->ch)
      continue;
    int gone = 0;
    __bx_chan_take(c->ch, &c->in, &c->inlen, &c->incap, &gone);
    if (c->state != 2 && c->inlen)
      more |= serve_client(c, 8u << 20);
    if (c->state != 2 && c->inlen >= 4 && !more) {
      /* a request that is still incomplete is fine; complete ones left by
       * the grab wait for the ungrab */
    }
    if (gone || c->state == 2) {
      __bx_flush_all();
      client_reap(c);
    }
  }
  __bx_flush_all();
  return more;
}

/* Also called from window messages; one that arrives while a request is being
 * handled (a Win32 call in a handler can dispatch them) must not serve. */
void __bx_serve(void) {
  if (!in_request)
    serve_pass();
}

/* ---- the thread ---- */

static void accept_pending(void) {
  AcquireSRWLockExclusive(&__bx.newlock);
  int n = __bx.npending;
  bx_chan *list[64];
  memcpy(list, __bx.pending, sizeof(bx_chan *) * (size_t)n);
  __bx.npending = 0;
  ReleaseSRWLockExclusive(&__bx.newlock);
  for (int i = 0; i < n; i++) {
    if (!client_new(list[i]))
      __bx_chan_close(list[i]);   /* too many clients: the client sees EOF */
  }
}

static DWORD __stdcall bx_thread(void *arg) {
  (void)arg;
  HANDLE ready = (HANDLE)arg;
  (void)ready;
  for (;;) {
    if (__bx.stopping)
      break;
    accept_pending();
    int more = serve_pass();
    __bx_host_pump();
    more |= serve_pass();
    __bx_host_flush();
    if (__bx.stopping)
      break;
    if (more)
      continue;
    MsgWaitForMultipleObjectsEx(1, &__bx_wake, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
  }
  return 0;
}

static void bx_atexit(void) {
  if (!__bx.started || !__bx.thread)
    return;
  __bx.stopping = 1;
  SetEvent(__bx_wake);
  /* let the thread leave its loop (it never holds a lock the exit needs),
   * but never block the exit for long */
  WaitForSingleObject(__bx.thread, 1000);
}

static INIT_ONCE start_once;
static int start_ok;

static BOOL __stdcall start_cb(PINIT_ONCE o, PVOID p, PVOID *ctx) {
  (void)o;
  (void)p;
  (void)ctx;
  InitializeSRWLock(&__bx.newlock);
  __bx_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
  if (!__bx_wake)
    return TRUE;
  if (__bx_host_init() < 0)
    return TRUE;
  __bx_atoms_init();
  __bx_windows_init();
  __bx_wm_init();
  __bx_clip_init();
  __bx_desk_init();
  __bx.started = 1;
  start_ok = 1;
  atexit(bx_atexit);
  return TRUE;
}

/* The server structures are built on the connecting thread (under the
 * once-lock); the thread that serves them starts here too. Windows (the
 * clipboard window included) are created later, on the BX thread. */
void __bx_start(void) {
  InitOnceExecuteOnce(&start_once, start_cb, NULL, NULL);
  if (start_ok && !__bx.thread) {
    AcquireSRWLockExclusive(&__bx.newlock);
    if (!__bx.thread)
      __bx.thread = CreateThread(NULL, 0, bx_thread, NULL, 0, &__bx.tid);
    ReleaseSRWLockExclusive(&__bx.newlock);
  }
}

void __bx_server_connect(bx_chan *ch) {
  __bx_start();
  if (!start_ok) {
    __bx_chan_close(ch);
    return;
  }
  AcquireSRWLockExclusive(&__bx.newlock);
  int queued = __bx.npending < 64;
  if (queued)
    __bx.pending[__bx.npending++] = ch;
  ReleaseSRWLockExclusive(&__bx.newlock);
  if (!queued)
    __bx_chan_close(ch);   /* too many connections at once: the client sees EOF */
  SetEvent(__bx_wake);
}
