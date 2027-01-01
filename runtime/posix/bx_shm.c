/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_shm.c - BX: MIT-SHM 1.1.
 *
 * The server attaches the client's System V segment (core_shm.c) with
 * shmat, as a server in another process would; both views show the same
 * memory, so PutImage copies once, from the segment to the window. Shared
 * pixmaps draw straight into the segment; they exist for the 32 bits per
 * pixel depths, whose layout in BX is the client's. */
#include <stdlib.h>
#include <string.h>
#include <sys/shm.h>
#include <unistd.h>
#include "bx_internal.h"

#define SHM_EVENT 65
#define SHM_ERROR 128
#define BadShmSeg SHM_ERROR

typedef struct shmem {   /* one attachment, shared by the id and its pixmaps */
  int refs, readonly;
  unsigned char *p;
  size_t size;
} shmem;

typedef struct shmseg {
  bx_xres x;
  shmem *m;
} shmseg;

static void mem_unref(shmem *m) {
  if (--m->refs > 0)
    return;
  shmdt(m->p);
  free(m);
}

static void seg_destroy(bx_xres *x) {
  mem_unref(((shmseg *)x)->m);
  free(x);
}

static int query_version(bx_req *r) {
  if (r->len != 4)
    return BX_BadLength;
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    p[1] = 1;   /* shared pixmaps */
    bx_wr16(r->c, p + 8, 1);
    bx_wr16(r->c, p + 10, 1);
    bx_wr16(r->c, p + 12, getuid());
    bx_wr16(r->c, p + 14, getgid());
    p[16] = 2;   /* ZPixmap */
  }
  return 0;
}

static int attach(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  int shmid = (int)R32(r, 8), ro = R8(r, 12);
  if (!__bx_id_ok(r->c, id)) {
    *bad = id;
    return BX_BadIDChoice;
  }
  if (ro > 1) {
    *bad = (uint32_t)ro;
    return BX_BadValue;
  }
  shmseg *s = calloc(1, sizeof *s);
  shmem *m = calloc(1, sizeof *m);
  struct shmid_ds ds;
  if (!s || !m) {
    free(s);
    free(m);
    return BX_BadAlloc;
  }
  m->p = shmat(shmid, NULL, ro ? SHM_RDONLY : 0);
  if (m->p == (unsigned char *)-1 || shmctl(shmid, IPC_STAT, &ds) < 0) {
    if (m->p != (unsigned char *)-1)
      shmdt(m->p);
    free(s);
    free(m);
    *bad = (uint32_t)shmid;
    return BX_BadAccess;
  }
  m->refs = 1;
  m->readonly = ro;
  m->size = ds.shm_segsz;
  s->m = m;
  if (__bx_xres_add(r->c, &s->x, id, BX_RES_SHMSEG, seg_destroy) < 0) {
    seg_destroy(&s->x);
    return BX_BadAlloc;
  }
  return 0;
}

/* the segment, if size bytes at offset off fit in it (else *err) */
static shmem *seg_get(uint32_t id, uint32_t off, size_t size, int write, uint32_t *bad, int *err) {
  shmseg *s = __bx_lookup(id, BX_RES_SHMSEG);
  if (!s) {
    *bad = id;
    *err = BadShmSeg;
    return NULL;
  }
  if (off > s->m->size || size > s->m->size - off) {
    *bad = off;
    *err = BX_BadAccess;
    return NULL;
  }
  if (write && s->m->readonly) {
    *bad = id;
    *err = BX_BadAccess;
    return NULL;
  }
  return s->m;
}

static int put_image(bx_req *r, uint32_t *bad) {
  if (r->len != 40)
    return BX_BadLength;
  int tw = R16(r, 12), th = R16(r, 14), sx = R16(r, 16), sy = R16(r, 18), w = R16(r, 20), h = R16(r, 22);
  int dx = (int16_t)R16(r, 24), dy = (int16_t)R16(r, 26);
  int depth = R8(r, 28), format = R8(r, 29), send = R8(r, 30);
  uint32_t segid = R32(r, 32), off = R32(r, 36);
  bx_target t;
  int err = __bx_draw_begin(r, &t, R32(r, 4), R32(r, 8), bad);
  if (err)
    return err;
  if (send > 1 || format > 2) {
    *bad = (uint32_t)(send > 1 ? send : format);
    err = BX_BadValue;
  }
  if (!err)
    err = __bx_image_match(t.d, format, depth, 0);
  size_t stride = 0;
  shmem *m = NULL;
  if (!err) {
    stride = __bx_image_stride(format, depth, tw);
    m = seg_get(segid, off, stride * (size_t)th * (size_t)(format == 1 ? depth : 1), 0, bad, &err);
    if (err == BX_BadAccess) {
      *bad = (uint32_t)tw;
      err = BX_BadValue;
    }
  }
  if (!err && (sx > tw || w > tw - sx)) {
    *bad = (uint32_t)(sx > tw ? sx : w);
    err = BX_BadValue;
  }
  if (!err && (sy > th || h > th - sy)) {
    *bad = (uint32_t)(sy > th ? sy : h);
    err = BX_BadValue;
  }
  if (!err)
    __bx_put_image(&t, format, depth, m->p + off, stride, th, sx, sy, w, h, dx, dy);
  __bx_target_done(&t);
  if (!err && send) {
    unsigned char ev[32];
    memset(ev, 0, sizeof ev);
    ev[0] = SHM_EVENT;
    bx_put32le(ev + 4, R32(r, 4));
    ev[8] = 3;   /* minor: PutImage */
    ev[10] = r->op;
    bx_put32le(ev + 12, segid);
    bx_put32le(ev + 16, off);
    __bx_event(r->c, ev);
  }
  return err;
}

static int get_image(bx_req *r, uint32_t *bad) {
  if (r->len != 32)
    return BX_BadLength;
  int x = (int16_t)R16(r, 8), y = (int16_t)R16(r, 10), w = R16(r, 12), h = R16(r, 14), format = R8(r, 20);
  uint32_t pm = R32(r, 16), off = R32(r, 28), visual;
  bx_drawable *d;
  size_t size;
  int err = __bx_get_image_check(r, R32(r, 4), format, x, y, w, h, pm, &d, &visual, &size, bad);
  if (err)
    return err;
  shmem *m = seg_get(R32(r, 24), off, size, 1, bad, &err);
  if (!m)
    return err;
  __bx_get_image(d, format, x, y, w, h, pm, m->p + off);
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    p[1] = d->depth;
    bx_wr32(r->c, p + 8, visual);
    bx_wr32(r->c, p + 12, (uint32_t)size);
  }
  return 0;
}

static void pixmap_release(bx_pixmap *p) { mem_unref(p->shared); }

static int create_pixmap(bx_req *r, uint32_t *bad) {
  if (r->len != 28)
    return BX_BadLength;
  uint32_t pid = R32(r, 4), did = R32(r, 8), off = R32(r, 24);
  int w = R16(r, 12), h = R16(r, 14), depth = R8(r, 16), err = 0;
  if (!__bx_id_ok(r->c, pid)) {
    *bad = pid;
    return BX_BadIDChoice;
  }
  if (!__bx_drawable_get(r, did, &err)) {
    *bad = did;
    return err;
  }
  if (!w || !h) {
    *bad = 0;
    return BX_BadValue;
  }
  if (depth != 1 && depth != 4 && depth != 8 && depth != 24 && depth != 32) {
    *bad = (uint32_t)depth;
    return BX_BadValue;
  }
  shmem *m = seg_get(R32(r, 20), off, __bx_image_stride(2, depth, w) * (size_t)h, 1, bad, &err);
  if (!m)
    return err;
  if (depth < 24 || off % 4)
    return BX_BadImplementation;   /* BX keeps these depths in another layout */
  bx_pixmap *p = calloc(1, sizeof *p);
  if (!p)
    return BX_BadAlloc;
  p->px = (uint32_t *)(void *)(m->p + off);
  p->shared = m;
  p->release = pixmap_release;
  m->refs++;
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

static int dispatch(bx_req *r, uint32_t *bad) {
  switch (r->data) {
  case 0: return query_version(r);
  case 1: return attach(r, bad);
  case 2: {
    if (r->len != 8)
      return BX_BadLength;
    shmseg *s = __bx_lookup(R32(r, 4), BX_RES_SHMSEG);
    if (!s) {
      *bad = R32(r, 4);
      return BadShmSeg;
    }
    __bx_xres_free(&s->x);
    return 0;
  }
  case 3: return put_image(r, bad);
  case 4: return get_image(r, bad);
  case 5: return create_pixmap(r, bad);
  }
  return BX_BadRequest;
}

static const char *const layouts[] = {"421144"};

const bx_ext __bx_ext_shm = {.name = "MIT-SHM", .major = 131, .first_event = SHM_EVENT, .nevents = 1,
                             .first_error = SHM_ERROR, .dispatch = dispatch, .ev_layout = layouts};
