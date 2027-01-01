/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_ext.c - BX: the extension registry, and the extensions too small for a
 * file of their own (BIG-REQUESTS, XC-MISC, Generic Event).
 *
 * Every extension is one bx_ext record: name, major opcode, first event and
 * error number, the request handler and the hooks for clients and windows
 * that go away. To add one, define its record in its own file, declare it in
 * bx_internal.h and list it in exts[] below. The opcode, event and error
 * numbers are fixed (the server and its clients are one build), but clients
 * must still ask with QueryExtension as the protocol demands. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

static int bigreq_dispatch(bx_req *r, uint32_t *bad) {
  bx_client *c = r->c;
  (void)bad;
  if (r->data != 0)
    return BX_BadRequest;
  if (r->len != 4)
    return BX_BadLength;
  c->big = 1;
  unsigned char *p = __bx_reply(c, 0);
  if (p)
    bx_wr32(c, p + 8, 4u << 20);
  return 0;
}

static int xcmisc_dispatch(bx_req *r, uint32_t *bad) {
  bx_client *c = r->c;
  (void)bad;
  if (r->data == 0) {   /* GetVersion */
    if (r->len != 8)
      return BX_BadLength;
    unsigned char *p = __bx_reply(c, 0);
    if (p) {
      bx_wr16(c, p + 8, 1);
      bx_wr16(c, p + 10, 1);
    }
    return 0;
  }
  if (r->data == 1) {   /* GetXIDRange: the largest free run */
    if (r->len != 4)
      return BX_BadLength;
    uint32_t best = 0, bestn = 0, run = 0, runn = 0;
    for (uint32_t i = 1; i <= c->mask; i++) {
      uint32_t id = c->base | i;
      if (!__bx_lookup_any(id)) {
        if (!runn)
          run = id;
        runn++;
        if (runn > bestn) {
          best = run;
          bestn = runn;
        }
      } else {
        runn = 0;
      }
      if (bestn > 4096 && !runn)
        break;
    }
    unsigned char *p = __bx_reply(c, 0);
    if (p) {
      bx_wr32(c, p + 8, best);
      bx_wr32(c, p + 12, bestn);
    }
    return 0;
  }
  if (r->data == 2) {   /* GetXIDList */
    if (r->len != 8)
      return BX_BadLength;
    uint32_t want = R32(r, 4);
    if (want > 65536)
      want = 65536;
    uint32_t *ids = malloc(sizeof(uint32_t) * (want ? want : 1));
    if (!ids)
      return BX_BadAlloc;
    uint32_t n = 0;
    for (uint32_t i = 1; i <= c->mask && n < want; i++)
      if (!__bx_lookup_any(c->base | i))
        ids[n++] = c->base | i;
    unsigned char *p = __bx_reply(c, (size_t)n * 4);
    if (p) {
      bx_wr32(c, p + 8, n);
      for (uint32_t i = 0; i < n; i++)
        bx_wr32(c, p + 32 + 4 * i, ids[i]);
    }
    free(ids);
    return 0;
  }
  return BX_BadRequest;
}

static int ge_dispatch(bx_req *r, uint32_t *bad) {
  bx_client *c = r->c;
  (void)bad;
  if (r->data != 0)
    return BX_BadRequest;
  if (r->len != 8)
    return BX_BadLength;
  unsigned char *p = __bx_reply(c, 0);
  if (p) {
    bx_wr16(c, p + 8, 1);
    bx_wr16(c, p + 10, 0);
  }
  return 0;
}

static const bx_ext ext_bigreq = {.name = "BIG-REQUESTS", .major = 128, .dispatch = bigreq_dispatch};
static const bx_ext ext_xcmisc = {.name = "XC-MISC", .major = 129, .dispatch = xcmisc_dispatch};
static const bx_ext ext_ge = {.name = "Generic Event Extension", .major = 130, .dispatch = ge_dispatch};

static const bx_ext *const exts[] = {
  &ext_bigreq,
  &ext_xcmisc,
  &ext_ge,
  &__bx_ext_shm,
  &__bx_ext_render,
  &__bx_ext_xfixes,
  &__bx_ext_damage,
  &__bx_ext_shape,
  &__bx_ext_xkb,
  &__bx_ext_randr,
  &__bx_ext_xinerama,
  &__bx_ext_sync,
};
#define NEXT (sizeof exts / sizeof exts[0])

/* ---- the server's side ---- */

int __bx_Extension(bx_req *r, uint32_t *bad) {
  for (size_t i = 0; i < NEXT; i++)
    if (exts[i]->major == r->op)
      return exts[i]->dispatch(r, bad);
  return BX_BadRequest;
}

const char *__bx_ext_event_layout(const unsigned char *ev) {
  int type = ev[0] & 0x7f;
  for (size_t i = 0; i < NEXT; i++) {
    const bx_ext *e = exts[i];
    if (e->nevents && type >= e->first_event && type < e->first_event + e->nevents)
      return e->layout_of ? e->layout_of(ev) : e->ev_layout[type - e->first_event];
  }
  return NULL;
}

void __bx_ext_client_gone(bx_client *c) {
  for (size_t i = 0; i < NEXT; i++)
    if (exts[i]->client_gone)
      exts[i]->client_gone(c);
}

void __bx_ext_window_gone(bx_window *w) {
  for (size_t i = 0; i < NEXT; i++)
    if (exts[i]->window_gone)
      exts[i]->window_gone(w);
}

int __bx_xres_add(bx_client *c, bx_xres *x, uint32_t id, int type, void (*destroy)(bx_xres *)) {
  x->r.id = id;
  x->r.type = (uint8_t)type;
  x->r.owner = c;
  x->destroy = destroy;
  return __bx_add(&x->r);
}

void __bx_xres_free(bx_xres *x) {
  __bx_remove(x->r.id);
  x->r.owner = NULL;
  x->destroy(x);
}

int __bx_QueryExtension(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len < 8)
    return BX_BadLength;
  size_t n = R16(r, 4);
  if (r->len != ((8 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  unsigned char *p = __bx_reply(r->c, 0);
  if (!p)
    return 0;
  for (size_t i = 0; i < NEXT; i++)
    if (strlen(exts[i]->name) == n && !memcmp(exts[i]->name, r->p + 8, n)) {
      p[8] = 1;
      p[9] = exts[i]->major;
      p[10] = exts[i]->first_event;
      p[11] = exts[i]->first_error;
      return 0;
    }
  return 0;
}

int __bx_ListExtensions(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len != 4)
    return BX_BadLength;
  size_t total = 0;
  for (size_t i = 0; i < NEXT; i++)
    total += 1 + strlen(exts[i]->name);
  unsigned char *p = __bx_reply(r->c, total);
  if (p) {
    p[1] = (unsigned char)NEXT;
    unsigned char *q = p + 32;
    for (size_t i = 0; i < NEXT; i++) {
      size_t l = strlen(exts[i]->name);
      *q++ = (unsigned char)l;
      memcpy(q, exts[i]->name, l);
      q += l;
    }
  }
  return 0;
}
