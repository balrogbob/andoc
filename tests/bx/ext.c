/* ext.c - the smaller extensions of BX: ext.exe l|B [AREA...]
 *
 * MIT-SHM, XFIXES, DAMAGE, SHAPE, XKEYBOARD, RANDR, XINERAMA and SYNC.
 * Built for x86_64-windows-posix it checks BX, built natively the reference
 * server; as in proto.c, "REF" lines must be the same for both. */
#include "xtest.h"
#include <sys/ipc.h>
#include <sys/shm.h>

static uint32_t hash_image(xc *c, uint32_t d, int w, int h) {
  uint32_t *px = xt_get(c, d, 0, 0, w, h);
  uint32_t v = px ? fnv32(px, (size_t)w * h * 4) : 0;
  free(px);
  return v;
}

/* ---- MIT-SHM ---- */

static void shm_put(xc *c, xext *e, uint32_t d, uint32_t gc, int tw, int th, int sx, int sy, int w, int h, int dx,
                    int dy, int depth, int format, int send, uint32_t seg, uint32_t off) {
  rq_begin(c, e->op, 3);
  rq32(c, d);
  rq32(c, gc);
  rq16(c, (uint32_t)tw);
  rq16(c, (uint32_t)th);
  rq16(c, (uint32_t)sx);
  rq16(c, (uint32_t)sy);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq16(c, (uint32_t)dx);
  rq16(c, (uint32_t)dy);
  rq8(c, (uint32_t)depth);
  rq8(c, (uint32_t)format);
  rq8(c, (uint32_t)send);
  rq8(c, 0);
  rq32(c, seg);
  rq32(c, off);
  rq_send(c);
}

static uint16_t shm_attach(xc *c, xext *e, uint32_t seg, int id, int ro) {
  rq_begin(c, e->op, 1);
  rq32(c, seg);
  rq32(c, (uint32_t)id);
  rq8(c, (uint32_t)ro);
  rqpad(c);
  return rq_send(c);
}

static void t_shm(xc *c) {
  xext e;
  if (!xt_ext(c, "MIT-SHM", &e)) {
    CHECK("shm.present", 0, "no MIT-SHM");
    return;
  }
  rq_begin(c, e.op, 0);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("shm.version", r && x16(c, r + 8) == 1 && r[16] == 2, "bad QueryVersion");
  free(r);
  const int W = 64, H = 48;
  int id = shmget(IPC_PRIVATE, 65536, IPC_CREAT | 0600);
  uint32_t *mem = shmat(id, NULL, 0);
  CHECK("shm.segment", id >= 0 && mem != (void *)-1, "shmget/shmat failed");
  if (mem == (void *)-1)
    return;
  uint32_t seg = xc_id(c), pm = xt_pixmap(c, 24, W, H), gc = xc_id(c);
  shm_attach(c, &e, seg, id, 0);
  xc_create_gc(c, gc, pm, 0, NULL);
  for (int i = 0; i < W * H; i++)
    mem[i] = (uint32_t)i * 2654435761u;
  CHECK("shm.attach", xt_clean(c), "errors");
  shm_put(c, &e, pm, gc, W, H, 0, 0, W, H, 0, 0, 24, 2, 1, seg, 0);
  unsigned char ev[32];
  int got = xc_event(c, e.event, ev, 5000);
  CHECK("shm.completion", got && x32(c, ev + 4) == pm && x16(c, ev + 8) == 3 && ev[10] == e.op && x32(c, ev + 12) == seg,
        "no ShmCompletion or bad fields");
  uint32_t *px = xt_get(c, pm, 0, 0, W, H);
  int same = px != NULL;
  for (int i = 0; px && i < W * H; i++)
    same &= px[i] == (mem[i] & 0xffffff);
  CHECK("shm.put", same, "pixels differ");
  free(px);
  /* a part of the image, clipped at the target's edges, and other formats */
  xt_fill(c, pm, 0x123456, 0, 0, W, H);
  shm_put(c, &e, pm, gc, W, H, 5, 7, 40, 30, -8, 25, 24, 2, 0, seg, 0);
  shm_put(c, &e, pm, gc, 50, 20, 3, 2, 40, 10, 20, 3, 1, 0, 0, seg, 100);    /* XYBitmap */
  shm_put(c, &e, pm, gc, 40, 8, 1, 1, 35, 7, 28, 14, 24, 1, 0, seg, 400);    /* XYPixmap */
  CHECK("shm.formats", xt_clean(c), "errors");
  printf("REF shm.formats %08x\n", hash_image(c, pm, W, H));
  uint32_t p8 = xt_pixmap(c, 8, 33, 9), gc8 = xc_id(c);
  xc_create_gc(c, gc8, p8, 0, NULL);
  shm_put(c, &e, p8, gc8, 33, 9, 0, 0, 33, 9, 0, 0, 8, 2, 0, seg, 64);
  printf("REF shm.depth8 %08x\n", hash_image(c, p8, 33, 9));
  /* GetImage back into the segment */
  for (int f = 1; f <= 2; f++) {
    memset(mem, 0xab, 65536);
    rq_begin(c, e.op, 4);
    rq32(c, pm);
    rq16(c, 4);
    rq16(c, 3);
    rq16(c, f == 1 ? 32 : 41);   /* the padding of XY scanlines is unspecified */
    rq16(c, 20);
    rq32(c, 0x00f0ffff);
    rq8(c, (uint32_t)f);
    rq8(c, 0);
    rq16(c, 0);
    rq32(c, seg);
    rq32(c, 1024);
    r = xc_reply(c, rq_send(c));
    printf("REF shm.get%d depth %d size %u %08x\n", f, r ? r[1] : 0, r ? x32(c, r + 12) : 0, fnv32(mem, 65536));
    free(r);
  }
  /* a shared pixmap: the client's writes are visible to the server, and back */
  uint32_t sp = xc_id(c);
  rq_begin(c, e.op, 5);
  rq32(c, sp);
  rq32(c, c->root);
  rq16(c, 32);
  rq16(c, 32);
  rq8(c, 24);
  rq8(c, 0);
  rq16(c, 0);
  rq32(c, seg);
  rq32(c, 4096);
  rq_send(c);
  xc_sync(c);
  for (int i = 0; i < 32 * 32; i++)
    mem[1024 + i] = 0x010203u * (uint32_t)(i % 80);
  xt_fill(c, sp, 0x00ff00, 3, 4, 5, 6);
  xc_sync(c);
  CHECK("shm.pixmap.write", (mem[1024 + 4 * 32 + 3] & 0xffffff) == 0x00ff00, "%x", mem[1024 + 4 * 32 + 3]);
  printf("REF shm.pixmap %08x\n", hash_image(c, sp, 32, 32));
  /* errors */
  shm_put(c, &e, pm, gc, W, H, 0, 0, W, H, 0, 0, 24, 2, 0, seg, 65536 - 100);
  CHECK("shm.err.range", xt_err(c, c->seq) == 2, "no BadValue for an image past the end");
  shm_put(c, &e, pm, gc, W, H, 10, 0, W, H, 0, 0, 24, 2, 0, seg, 0);
  CHECK("shm.err.source", xt_err(c, c->seq) == 2, "no BadValue");
  shm_put(c, &e, pm, gc, W, H, 0, 0, W, H, 0, 0, 32, 2, 0, seg, 0);
  CHECK("shm.err.depth", xt_err(c, c->seq) == 8, "no BadMatch");
  shm_put(c, &e, pm, gc, W, H, 0, 0, W, H, 0, 0, 24, 2, 0, seg + 1000, 0);
  CHECK("shm.err.seg", xt_err(c, c->seq) == e.error, "no BadShmSeg");
  uint16_t s = shm_attach(c, &e, xc_id(c), 0x7ffffff0, 0);
  CHECK("shm.err.attach", xt_err(c, s) == 10, "no BadAccess");
  rq_begin(c, e.op, 2);
  rq32(c, seg);
  rq_send(c);
  xt_fill(c, sp, 0x0000ff, 0, 0, 1, 1);   /* the pixmap keeps the memory */
  CHECK("shm.detach", xt_clean(c) && (mem[1024] & 0xffffff) == 0xff, "pixmap lost its memory");
  xc_simple(c, 54, sp);
  xc_sync(c);
  struct shmid_ds ds;
  CHECK("shm.nattch", shmctl(id, IPC_STAT, &ds) == 0 && ds.shm_nattch == 1, "server still attached");
  shmctl(id, IPC_RMID, NULL);
  shmdt(mem);
  xc_simple(c, 54, pm);
  xc_simple(c, 54, p8);
}

/* ---- helpers for the areas below ---- */

/* prints the queued events of type t (after a round trip) as one REF line
 * and drops all events; fmt: a letter per field from byte 4 on: 2 16-bit, 4
 * 32-bit, i id (relative to the client's), t skipped time, 1 byte. For a
 * client of the other byte order the detail byte and ids are left out: the
 * reference does not fill the byte in, and the areas before used other ids. */
static void ev_ref(xc *c, const char *name, int t, const char *fmt) {
  xc_sync(c);
  printf("REF %s", name);
  unsigned char ev[32];
  while (xc_event(c, t, ev, 0)) {
    printf(" [%d", c->msb ? -1 : ev[1]);
    size_t o = 4;
    for (const char *f = fmt; *f; f++) {
      if (*f == '2') {
        printf(" %d", (int16_t)x16(c, ev + o));
        o += 2;
      } else if (*f == '1') {
        printf(" %d", ev[o++]);
      } else {
        uint32_t v = x32(c, ev + o);
        if (*f == '4')
          printf(" %u", v);
        else if (*f == 'i' && !c->msb)
          printf(" %x", v >= c->base && v <= (c->base | c->mask) ? v - c->base : v);
        o += 4;
      }
    }
    printf("]");
  }
  printf("\n");
  xc_drop_events(c);
}

static uint32_t top_window(xc *c, int w, int h, uint32_t bg) {
  uint32_t id = xc_id(c), v[] = {bg, 1};
  xc_create_window(c, id, c->root, 40, 30, w, h, 0, 1, 0x2 | 0x200, v);
  return id;
}

static uint32_t child_window(xc *c, uint32_t p, int x, int y, int w, int h, int bw, uint32_t bg) {
  uint32_t id = xc_id(c), v[] = {bg};
  xc_create_window(c, id, p, x, y, w, h, bw, 1, 0x2, v);
  return id;
}

static void rects(xc *c, const int16_t *r, int n) {
  for (int i = 0; i < 4 * n; i++)
    rq16(c, (uint32_t)r[i]);
}

/* ---- XFIXES ---- */

static xext XF;

static uint32_t region(xc *c, const int16_t *r, int n) {
  uint32_t id = xc_id(c);
  rq_begin(c, XF.op, 5);
  rq32(c, id);
  rects(c, r, n);
  rq_send(c);
  return id;
}

static void region_ref(xc *c, const char *name, uint32_t id) {
  rq_begin(c, XF.op, 19);
  rq32(c, id);
  unsigned char *r = xc_reply(c, rq_send(c));
  printf("REF %s", name);
  if (r) {
    int n = (int)x32(c, r + 4) / 2;
    for (int i = -1; i < n; i++) {
      unsigned char *p = i < 0 ? r + 8 : r + 32 + 8 * i;
      printf(" %d,%d,%d,%d%s", (int16_t)x16(c, p), (int16_t)x16(c, p + 2), x16(c, p + 4), x16(c, p + 6), i < 0 ? ":" : "");
    }
  }
  printf("\n");
  free(r);
}

static void xf4(xc *c, int minor, int n, uint32_t a, uint32_t b, uint32_t d, uint32_t e) {
  uint32_t v[4] = {a, b, d, e};
  rq_begin(c, XF.op, (uint8_t)minor);
  for (int i = 0; i < n; i++)
    rq32(c, v[i]);
  rq_send(c);
}

static int xf_open(xc *c) {
  if (!xt_ext(c, "XFIXES", &XF)) {
    CHECK("xfixes.present", 0, "no XFIXES");
    return 0;
  }
  rq_begin(c, XF.op, 0);
  rq32(c, 4);
  rq32(c, 0);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("xfixes.version", r && x32(c, r + 8) == 4, "bad version");
  free(r);
  return 1;
}

static void t_xfixes(xc *c) {
  if (!xf_open(c))
    return;
  static const int16_t ra[] = {0, 0, 20, 10, 10, 5, 30, 20, 60, 40, 5, 5}, rb[] = {15, 8, 10, 30, 0, 0, 4, 4};
  uint32_t a = region(c, ra, 3), b = region(c, rb, 2), d = region(c, NULL, 0);
  region_ref(c, "xfixes.create", a);
  static const char *n[] = {"union", "intersect", "subtract"};
  for (int i = 0; i < 3; i++) {
    char nm[40];
    xf4(c, 13 + i, 3, a, b, d, 0);
    snprintf(nm, sizeof nm, "xfixes.%s", n[i]);
    region_ref(c, nm, d);
  }
  rq_begin(c, XF.op, 16);
  static const int16_t inv[] = {-5, -5, 50, 50};
  rq32(c, a);
  rects(c, inv, 1);
  rq32(c, d);
  rq_send(c);
  region_ref(c, "xfixes.invert", d);
  rq_begin(c, XF.op, 28);
  rq32(c, a);
  rq32(c, d);
  rq16(c, 1);
  rq16(c, 2);
  rq16(c, 3);
  rq16(c, 4);
  rq_send(c);
  region_ref(c, "xfixes.expand", d);
  xf4(c, 18, 2, a, d, 0, 0);
  region_ref(c, "xfixes.extents", d);
  xf4(c, 12, 2, b, d, 0, 0);
  xf4(c, 17, 2, d, c->msb ? 7u << 16 | 0xfffd : 7 | 0xfffd0000u, 0, 0);
  region_ref(c, "xfixes.translate", d);
  xf4(c, 10, 1, d, 0, 0, 0);
  xf4(c, 18, 2, a, d, 0, 0);
  CHECK("xfixes.err.region", xt_err(c, c->seq) == XF.error, "no BadRegion");
  /* from a bitmap, a window, a GC and a picture; clips from regions */
  uint32_t bm = xt_pixmap(c, 1, 16, 8), f = xc_id(c), gc = xc_id(c), pm = xt_pixmap(c, 24, 64, 48);
  xt_fill(c, bm, 0, 0, 0, 16, 8);
  xt_fill(c, bm, 1, 2, 1, 5, 4);
  xt_fill(c, bm, 1, 5, 3, 9, 3);
  xf4(c, 6, 2, f, bm, 0, 0);
  region_ref(c, "xfixes.bitmap", f);
  uint32_t v[] = {0xff0000};
  xc_create_gc(c, gc, pm, 4, v);
  xf4(c, 8, 2, xc_id(c), gc, 0, 0);
  CHECK("xfixes.gc.noclip", xt_err(c, c->seq) == 8, "no BadMatch");
  xt_fill(c, pm, 0, 0, 0, 64, 48);
  rq_begin(c, XF.op, 20);
  rq32(c, gc);
  rq32(c, a);
  rq16(c, 3);
  rq16(c, 4);
  rq_send(c);
  rq_begin(c, 70, 0);
  rq32(c, pm);
  rq32(c, gc);
  static const int16_t all[] = {0, 0, 64, 48};
  rects(c, all, 1);
  rq_send(c);
  printf("REF xfixes.gcclip %08x\n", hash_image(c, pm, 64, 48));
  uint32_t g = xc_id(c);
  xf4(c, 8, 2, g, gc, 0, 0);
  region_ref(c, "xfixes.fromgc", g);
  CHECK("xfixes.regions", xt_clean(c), "errors");
  /* selections */
  uint32_t w = top_window(c, 50, 50, 0), sel = xc_intern(c, "BX_TEST_SELECTION", 0), w2 = child_window(c, w, 0, 0, 5, 5, 0, 0);
  xf4(c, 2, 3, w, sel, 7, 0);
  for (int i = 0; i < 3; i++) {
    rq_begin(c, 22, 0);
    rq32(c, i == 1 ? 0 : w2);
    rq32(c, sel);
    rq32(c, 0);
    rq_send(c);
  }
  xc_simple(c, 4, w2);
  /* the reference garbles the subtype for a client of the other byte order,
   * and exits when one asks about cursor names */
  int refbug = c->msb && !is_bx;
  if (c->msb) {
    xc_sync(c);
    xc_drop_events(c);
  }
  else
    ev_ref(c, "xfixes.selection", XF.event, "iit");
  xc o;
  if (xc_open(&o, 0) == 0) {
    uint32_t ow = xc_id(&o);
    xc_create_window(&o, ow, o.root, 0, 0, 5, 5, 0, 1, 0, NULL);
    rq_begin(&o, 22, 0);
    rq32(&o, ow);
    rq32(&o, sel);
    rq32(&o, 0);
    rq_send(&o);
    xc_sync(&o);
    xc_close(&o);
    unsigned char ev[32];
    int ok = xc_event(c, XF.event, ev, 3000) && ev[1] == 0;
    ok = ok && xc_event(c, XF.event, ev, 3000) && ev[1] == 2 && x32(c, ev + 8) == 0;
    CHECK("xfixes.selection.closed", ok || refbug, "no event when the owner went away");
  }
  /* cursors */
  rq_begin(c, XF.op, 4);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("xfixes.cursor.image", r && x32(c, r + 4) == (uint32_t)x16(c, r + 12) * x16(c, r + 14), "bad GetCursorImage");
  free(r);
  if (refbug)
    return;
  uint32_t src = xt_pixmap(c, 1, 8, 8), cu = xc_id(c);
  xt_fill(c, src, 1, 0, 0, 8, 8);
  rq_begin(c, 93, 0);
  rq32(c, cu);
  rq32(c, src);
  rq32(c, 0);
  for (int i = 0; i < 6; i++)
    rq16(c, i < 3 ? 0xffff : 0);
  rq32(c, 0);
  rq_send(c);
  rq_begin(c, XF.op, 23);
  rq32(c, cu);
  rq16(c, 7);
  rq16(c, 0);
  rqbytes(c, "bx_test", 7);
  rq_send(c);
  rq_begin(c, XF.op, 24);
  rq32(c, cu);
  r = xc_reply(c, rq_send(c));
  CHECK("xfixes.cursor.name", r && x16(c, r + 12) == 7 && !memcmp(r + 32, "bx_test", 7), "bad GetCursorName");
  free(r);
  xf4(c, 30, 1, w, 0, 0, 0);
  CHECK("xfixes.err.show", xt_err(c, c->seq) == 8, "no BadMatch");
  xf4(c, 29, 1, w, 0, 0, 0);
  xf4(c, 30, 1, w, 0, 0, 0);
  xc_simple(c, 4, w);
}

/* ---- DAMAGE ---- */

static void t_damage(xc *c) {
  xext e;
  if (!xf_open(c) || !xt_ext(c, "DAMAGE", &e)) {
    CHECK("damage.present", 0, "no DAMAGE");
    return;
  }
  rq_begin(c, e.op, 0);
  rq32(c, 1);
  rq32(c, 1);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("damage.version", r && x32(c, r + 8) == 1 && x32(c, r + 12) == 1, "not 1.1");
  free(r);
  static const char *ln[] = {"raw", "delta", "bbox", "nonempty"};
  for (int k = 0; k < 2; k++)
    for (int l = 0; l < 4; l++) {
      char n[48];
      uint32_t d, ch = 0, dm = xc_id(c), parts = region(c, NULL, 0);
      if (k) {
        d = top_window(c, 100, 80, 0x404040);
        ch = child_window(c, d, 20, 10, 30, 30, 0, 0x808080);
        xc_simple(c, 8, ch);
        xc_simple(c, 8, d);
      } else {
        d = xt_pixmap(c, 24, 100, 80);
      }
      xc_sync(c);
      rq_begin(c, e.op, 1);
      rq32(c, dm);
      rq32(c, d);
      rq8(c, (uint32_t)l);
      rqpad(c);
      rq_send(c);
#define SUB(rep, prt)      \
  do {                     \
    rq_begin(c, e.op, 3);  \
    rq32(c, dm);           \
    rq32(c, rep);          \
    rq32(c, prt);          \
    rq_send(c);            \
  } while (0)
      snprintf(n, sizeof n, "damage.%s.%s.create", k ? "window" : "pixmap", ln[l]);
      ev_ref(c, n, e.event, "iit22222222");
      SUB(0, 0);
      xt_fill(c, d, 1, 10, 10, 20, 20);
      xt_fill(c, d, 2, 15, 15, 5, 5);     /* inside the first */
      xt_fill(c, d, 3, 25, 25, 20, 10);   /* overlapping it */
      xt_fill(c, d, 4, 90, 70, 50, 50);   /* clipped */
      if (k)
        xt_fill(c, ch, 5, 5, 5, 60, 60);  /* an inferior */
      snprintf(n, sizeof n, "damage.%s.%s.draw", k ? "window" : "pixmap", ln[l]);
      ev_ref(c, n, e.event, "iit22222222");
      static const int16_t rp[] = {0, 0, 30, 30};
      uint32_t rep = region(c, rp, 1);
      SUB(rep, parts);
      snprintf(n, sizeof n, "damage.%s.%s.subtract", k ? "window" : "pixmap", ln[l]);
      ev_ref(c, n, e.event, "iit22222222");
      if (l) {
        snprintf(n, sizeof n, "damage.%s.%s.parts", k ? "window" : "pixmap", ln[l]);
        region_ref(c, n, parts);
      }
      SUB(0, parts);
      if (l) {
        snprintf(n, sizeof n, "damage.%s.%s.rest", k ? "window" : "pixmap", ln[l]);
        region_ref(c, n, parts);
      }
      if (!c->msb) {   /* the reference finds a swapped length wrong */
        rq_begin(c, e.op, 4);
        rq32(c, d);
        rq32(c, rep);
        rq_send(c);
        snprintf(n, sizeof n, "damage.%s.%s.add", k ? "window" : "pixmap", ln[l]);
        ev_ref(c, n, e.event, "iit22222222");
      }
      xc_simple(c, k ? 4 : 54, d);
      xc_sync(c);
      xc_drop_events(c);
      if (k) {   /* the damage went with its window */
        rq_begin(c, e.op, 2);
        rq32(c, dm);
        rq_send(c);
        CHECK("damage.gone", xt_err(c, c->seq) == e.error, "no BadDamage");
      }
    }
}

/* ---- SHAPE ---- */

static xext SH;

static void shape_rects(xc *c, uint32_t w, int op, int kind, int x, int y, const int16_t *r, int n) {
  rq_begin(c, SH.op, 1);
  rq8(c, (uint32_t)op);
  rq8(c, (uint32_t)kind);
  rq8(c, 0);
  rq8(c, 0);
  rq32(c, w);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rects(c, r, n);
  rq_send(c);
}

static void shape_ref(xc *c, const char *name, uint32_t w) {
  rq_begin(c, SH.op, 5);
  rq32(c, w);
  unsigned char *r = xc_reply(c, rq_send(c));
  printf("REF %s", name);
  if (r) {
    printf(" %d %d", r[8], r[9]);
    for (int i = 12; i < 28; i += 2)
      printf(" %d", (int16_t)x16(c, r + i));
  }
  free(r);
  for (int k = 0; k < 3; k++) {
    rq_begin(c, SH.op, 8);
    rq32(c, w);
    rq32(c, c->msb ? (uint32_t)k << 24 : (uint32_t)k);
    r = xc_reply(c, rq_send(c));
    printf(" /");
    /* the reference gives an unshaped window with a border too small a size */
    if (r && x32(c, r + 8) == 1 && (int16_t)x16(c, r + 32) == -4 && x16(c, r + 36) == (is_bx ? 68 : 64))
      printf(" all");
    else
      for (uint32_t i = 0; r && i < x32(c, r + 8); i++)
        printf(" %d,%d,%d,%d", (int16_t)x16(c, r + 32 + 8 * i), (int16_t)x16(c, r + 34 + 8 * i), x16(c, r + 36 + 8 * i),
             x16(c, r + 38 + 8 * i));
    free(r);
  }
  printf("\n");
}

static void t_shape(xc *c) {
  if (!xt_ext(c, "SHAPE", &SH)) {
    CHECK("shape.present", 0, "no SHAPE");
    return;
  }
  uint32_t top = top_window(c, 120, 90, 0x202020), w = child_window(c, top, 10, 10, 60, 50, 4, 0xffffff);
  uint32_t u = child_window(c, top, 40, 30, 50, 50, 0, 0x00ff00), v[] = {0x8000}, bc[] = {0xff0000};
  rq_begin(c, 2, 0);
  rq32(c, w);
  rq32(c, 1u << 3);
  rq32(c, bc[0]);
  rq_send(c);
  for (int i = 0; i < 3; i++) {
    rq_begin(c, 2, 0);
    rq32(c, i == 0 ? top : i == 1 ? w : u);
    rq32(c, 1u << 11);
    rq32(c, v[0]);
    rq_send(c);
  }
  xc_simple(c, 9, top);
  xc_simple(c, 8, top);
  shape_ref(c, "shape.default", w);
  xc_sync(c);
  xc_drop_events(c);
  rq_begin(c, SH.op, 6);
  rq32(c, w);
  rq8(c, 1);
  rqpad(c);
  rq_send(c);
  static const int16_t r1[] = {-4, -4, 40, 20, 10, 10, 50, 30}, r2[] = {0, 0, 30, 30}, r3[] = {5, 5, 20, 100};
  shape_rects(c, u, 0, 0, 3, 2, r1, 2);
  ev_ref(c, "shape.expose.upper", 12, "i22222");
  shape_rects(c, w, 0, 0, 0, 0, r1, 2);
  rq_begin(c, SH.op, 5);
  rq32(c, w);
  free(xc_reply(c, rq_send(c)));
  {
    unsigned char keep[32];
    int got = xc_event(c, SH.event, keep, 1000);
    CHECK("shape.notify", got && keep[1] == 0 && x32(c, keep + 4) == w && keep[20] == 1, "no ShapeNotify");
    if (got)
      printf("REF shape.notify %d %d %d %d\n", (int16_t)x16(c, keep + 8), (int16_t)x16(c, keep + 10), x16(c, keep + 12),
             x16(c, keep + 14));
  }
  xc_drop_events(c);
  printf("REF shape.pixels.bounding %08x\n", hash_image(c, top, 120, 90));
  shape_rects(c, w, 0, 1, 2, 1, r2, 1);
  printf("REF shape.pixels.clip %08x\n", hash_image(c, top, 120, 90));
  shape_ref(c, "shape.set", w);
  static const char *on[] = {"set", "union", "intersect", "subtract", "invert"};
  for (int op = 1; op < 5; op++)
    for (int k = 0; k < 2; k++) {
      char n[40];
      if (k) {   /* from an unshaped destination: None first */
        rq_begin(c, SH.op, 2);
        rq32(c, 0);
        rq32(c, w);
        rq32(c, 0);
        rq32(c, 0);
        rq_send(c);
      } else {
        shape_rects(c, w, 0, 0, 0, 0, r1, 2);
      }
      shape_rects(c, w, op, 0, 1, 1, r3, 1);
      snprintf(n, sizeof n, "shape.%s.%s", on[op], k ? "unshaped" : "shaped");
      shape_ref(c, n, w);
      printf("REF shape.pixels.%s%d %08x\n", on[op], k, hash_image(c, top, 120, 90));
    }
  shape_rects(c, w, 0, 2, 0, 0, r2, 1);
  rq_begin(c, SH.op, 4);   /* Offset */
  rq32(c, c->msb ? 2u << 24 : 2);
  rq32(c, w);
  rq16(c, 5);
  rq16(c, (uint32_t)-3);
  rq_send(c);
  rq_begin(c, SH.op, 3);   /* Combine: u's bounding = w's input */
  rq8(c, 0);
  rq8(c, 0);
  rq8(c, 2);
  rq8(c, 0);
  rq32(c, u);
  rq16(c, 1);
  rq16(c, 2);
  rq32(c, w);
  rq_send(c);
  shape_ref(c, "shape.offset", w);
  shape_ref(c, "shape.combine", u);
  printf("REF shape.pixels.combine %08x\n", hash_image(c, top, 120, 90));
  /* a shaped top-level: contents still drawn inside the shape */
  shape_rects(c, top, 0, 0, 0, 0, r1, 2);
  shape_rects(c, w, 0, 2, 0, 0, NULL, 0);
  CHECK("shape.requests", xt_clean(c), "errors");
  rq_begin(c, SH.op, 1);
  rq32(c, c->msb ? 9u << 24 : 9);
  rq32(c, w);
  rq32(c, 0);
  rq_send(c);
  CHECK("shape.err.op", xt_err(c, c->seq) == 2, "no BadValue");
  xc_simple(c, 4, top);
}

/* ---- XKEYBOARD ---- */

static int popc(uint32_t v) {
  int n = 0;
  for (; v; v &= v - 1)
    n++;
  return n;
}

static xext XK;

static unsigned char *xkb_req(xc *c, int minor, int n, uint32_t a, uint32_t b, uint32_t d) {
  uint32_t v[3] = {a, b, d};
  rq_begin(c, XK.op, (uint8_t)minor);
  rq16(c, 0x100);
  rq16(c, 0);
  for (int i = 0; i < n; i++)
    rq32(c, v[i]);
  return xc_reply(c, rq_send(c));
}

/* decodes a complete GetMap reply as the protocol lays it out and compares
 * the keysyms with the core keyboard mapping */
static void xkb_map(xc *c) {
  rq_begin(c, XK.op, 8);
  rq16(c, 0x100);
  rq16(c, 0xff);
  for (int i = 0; i < 5; i++)
    rq32(c, 0);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("xkb.map", r != NULL, "no reply");
  if (!r)
    return;
  size_t end = 32 + 4 * (size_t)x32(c, r + 4), o = 40;
  int lo = r[10], n = r[20], bad = 0, ntypes = r[15], levels[256] = {0};
  CHECK("xkb.map.header", x16(c, r + 12) == 0xff && r[14] == 0 && ntypes == r[16] && ntypes >= 4 && r[17] == lo &&
        n == r[11] - lo + 1 && r[18] | r[19], "present %x types %d keys %d", x16(c, r + 12), ntypes, n);
  for (int i = 0; i < ntypes && o < end; i++) {
    levels[i] = r[o + 4];
    for (int k = 0; k < r[o + 5]; k++) {
      unsigned char *e = r + o + 8 + 8 * k;
      bad += e[2] >= levels[i] || (e[1] & ~r[o]);   /* the level exists, the modifiers are the type's */
    }
    o += 8 + (size_t)r[o + 5] * (r[o + 6] ? 12 : 8);
  }
  CHECK("xkb.map.types", !bad && levels[0] == 1 && levels[1] == 2 && levels[2] == 2 && levels[3] == 2, "%d bad entries", bad);
  rq_begin(c, 101, 0);
  rq8(c, (uint32_t)lo);
  rq8(c, (uint32_t)n);
  rqpad(c);
  unsigned char *km = xc_reply(c, rq_send(c));
  int per = km ? km[1] : 0, total = 0, differ = 0, wide = 0;
  for (int i = 0; i < n && o < end; i++) {
    int w = r[o + 5], ns = x16(c, r + o + 6), g = r[o + 4] & 15;
    wide += g && (ns != w * g || r[o] >= ntypes || w < levels[r[o]]);
    for (int k = 0; k < 2 && k < w; k++) {
      uint32_t a = x32(c, r + o + 8 + 4 * k), b = x32(c, km + 32 + 4 * (i * per + k));
      differ += a && a != b;
    }
    total += ns;
    o += 8 + 4 * (size_t)ns;
  }
  CHECK("xkb.map.syms", !differ && !wide && total == x16(c, r + 18), "%d keysyms differ, %d keys inconsistent", differ, wide);
  free(km);
  int na = 0;
  for (int i = 0; i < r[24]; i++)
    na += r[o + i];
  CHECK("xkb.map.actions", na == x16(c, r + 22), "%d actions", na);
  o += (size_t)(r[24] + 3) / 4 * 4 + 8 * (size_t)na + 4 * (size_t)r[27];
  o += (size_t)(popc(x16(c, r + 38)) + 3) / 4 * 4 + (size_t)(2 * r[30] + 3) / 4 * 4;
  uint8_t mods[256] = {0};
  for (int i = 0; i < r[33]; i++)
    mods[r[o + 2 * i]] = r[o + 2 * i + 1];
  o += (size_t)(2 * r[33] + 3) / 4 * 4 + 4 * (size_t)r[36];
  CHECK("xkb.map.length", o == end, "decoded %u of %u bytes", (unsigned)o, (unsigned)end);
  rq_begin(c, 119, 0);
  unsigned char *mm = xc_reply(c, rq_send(c));
  int miss = 0;
  for (int i = 0; mm && i < 8 * mm[1]; i++)
    miss += mm[32 + i] && !(mods[mm[32 + i]] >> (i / mm[1]) & 1);
  CHECK("xkb.map.modmap", mm && !miss, "%d keys differ from the core modifier map", miss);
  free(mm);
  free(r);
}

static void t_xkb(xc *c) {
  if (!xt_ext(c, "XKEYBOARD", &XK)) {
    CHECK("xkb.present", 0, "no XKEYBOARD");
    return;
  }
  rq_begin(c, XK.op, 0);
  rq16(c, 1);
  rq16(c, 0);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("xkb.use", r && r[1] == 1 && x16(c, r + 8) == 1, "UseExtension failed");
  free(r);
  r = xkb_req(c, 4, 0, 0, 0, 0);
  printf("REF xkb.state %d %d\n", r ? r[1] : -1, r ? r[8] : -1);   /* device, modifiers */
  free(r);
  xkb_map(c);
  /* names: walk the reply */
  r = xkb_req(c, 17, 1, 0x3fff, 0, 0);
  if (c->msb && !is_bx) {
    /* the reference swaps this reply wrongly */
  } else if (r) {
    uint32_t w = x32(c, r + 8);
    size_t o = 32, end = 32 + 4 * (size_t)x32(c, r + 4);
    o += 4 * (size_t)popc(w & 0x3f) + (w & 0x40 ? 4u * r[14] : 0);
    if (w & 0x80)
      o += (size_t)(r[14] + 3) / 4 * 4 + 4 * (size_t)x16(c, r + 26);
    o += w & 0x100 ? 4 * (size_t)popc(x32(c, r + 20)) : 0;
    o += (w & 0x800 ? 4 * (size_t)popc(x16(c, r + 16)) : 0) + (w & 0x1000 ? 4 * (size_t)popc(r[15]) : 0);
    unsigned char *k = r + o - 4 * r[18];
    CHECK("xkb.names.keys", !memcmp(k + 4 * 38, "AC01", 4) && !memcmp(k + 4 * 50, "LFSH", 4) && !memcmp(k + 4 * 36, "RTRN", 4),
          "key names are not the usual ones");
    o += (w & 0x200 ? 4u * r[19] : 0) + (w & 0x400 ? 8u * r[25] : 0) + (w & 0x2000 ? 4u * r[24] : 0);
    CHECK("xkb.names", o == end, "decoded %u of %u bytes", (unsigned)o, (unsigned)end);
  } else {
    CHECK("xkb.names", 0, "no reply");
  }
  free(r);
  r = xkb_req(c, 6, 0, 0, 0, 0);
  CHECK("xkb.controls", r && x32(c, r + 4) == 15 && r[9] == 1 && x16(c, r + 20) && x32(c, r + 56) & 1, "bad GetControls");
  free(r);
  rq_begin(c, XK.op, 10);   /* GetCompatMap, all */
  rq16(c, 0x100);
  rq8(c, 15);
  rq8(c, 1);
  rq32(c, 0);
  r = xc_reply(c, rq_send(c));
  CHECK("xkb.compat", r && x32(c, r + 4) == 4u * x16(c, r + 12) + (uint32_t)popc(r[8]), "bad GetCompatMap");
  free(r);
  r = xkb_req(c, 13, 1, 0xffffffff, 0, 0);
  CHECK("xkb.indicators", r && r[16] == 32 && x32(c, r + 4) == 96, "bad GetIndicatorMap");
  free(r);
  rq_begin(c, XK.op, 24);   /* GetDeviceInfo */
  rq16(c, 0x100);
  for (int i = 0; i < 5; i++)
    rq16(c, 0);
  r = xc_reply(c, rq_send(c));
  CHECK("xkb.device", r && x16(c, r + 32) > 0, "bad GetDeviceInfo");
  printf("REF xkb.device %d\n", r ? r[1] : -1);
  free(r);
  /* detectable autorepeat */
  rq_begin(c, XK.op, 21);
  rq16(c, 0x100);
  rq16(c, 0);
  rq32(c, 1);
  rq32(c, 1);
  for (int i = 0; i < 3; i++)
    rq32(c, 0);
  r = xc_reply(c, rq_send(c));
  CHECK("xkb.perclient", r && x32(c, r + 12) & 1, "detectable autorepeat not set");
  free(r);
  /* SelectEvents: state changes and all map changes */
  rq_begin(c, XK.op, 1);
  rq16(c, 0x100);
  rq16(c, 6);
  rq16(c, 0);
  rq16(c, 0);
  rq16(c, 0xff);
  rq16(c, 0xff);
  rq16(c, 0x3fff);
  rq16(c, 0x3fff);
  rq_send(c);
  CHECK("xkb.select", xt_clean(c), "errors");
  rq_begin(c, XK.op, 4);
  rq16(c, 77);
  rq16(c, 0);
  int e = xt_err(c, rq_send(c));
  CHECK("xkb.err.device", e == XK.error || (!is_bx && e), "error %d, not BadKeyboard", e);
}

/* ---- RANDR and XINERAMA ---- */

static unsigned char *simple(xc *c, int op, int minor, int n, uint32_t a, uint32_t b) {
  rq_begin(c, (uint8_t)op, (uint8_t)minor);
  if (n > 0)
    rq32(c, a);
  if (n > 1)
    rq32(c, b);
  return xc_reply(c, rq_send(c));
}

static void t_randr(xc *c) {
  xext R;
  if (!xt_ext(c, "RANDR", &R)) {
    CHECK("randr.present", 0, "no RANDR");
    return;
  }
  unsigned char *r = simple(c, R.op, 0, 2, 1, 3);
  CHECK("randr.version", r && x32(c, r + 8) == 1 && x32(c, r + 12) >= 3, "bad QueryVersion");
  free(r);
  int sw = 0, sh = 0;
  rq_begin(c, 14, 0);        /* GetGeometry of the root */
  rq32(c, c->root);
  r = xc_reply(c, rq_send(c));
  if (r) {
    sw = x16(c, r + 16);
    sh = x16(c, r + 18);
  }
  free(r);
  r = simple(c, R.op, 5, 1, c->root, 0);
  CHECK("randr.info", (c->msb && !is_bx) || (r && x32(c, r + 8) == c->root && x16(c, r + 20) >= 1 &&
        x16(c, r + 32) == sw), "bad GetScreenInfo");
  free(r);
  r = simple(c, R.op, 6, 1, c->root, 0);
  CHECK("randr.range", r && x16(c, r + 8) <= sw && x16(c, r + 12) >= sw && x16(c, r + 14) >= sh, "bad GetScreenSizeRange");
  free(r);
  uint32_t crtc = 0, out = 0, time = 0;
  for (int minor = 8; minor <= 25; minor += 17) {
    r = simple(c, R.op, minor, 1, c->root, 0);
    CHECK("randr.resources", r != NULL, "no reply to %d", minor);
    if (!r)
      return;
    int nc = x16(c, r + 16), no = x16(c, r + 18), nm = x16(c, r + 20), nb = x16(c, r + 22), sum = 0;
    unsigned char *m = r + 32 + 4 * (nc + no);
    for (int i = 0; i < nm; i++)
      sum += x16(c, m + 32 * i + 26);
    CHECK("randr.resources.layout", nc >= 1 && no >= 1 && nm >= 1 && sum == nb &&
          x32(c, r + 4) == (uint32_t)(nc + no + 8 * nm + (nb + 3) / 4), "crtcs %d outputs %d modes %d names %d/%d", nc, no, nm, sum, nb);
    time = x32(c, r + 12);
    crtc = x32(c, r + 32);
    out = x32(c, r + 32 + 4 * nc);
    free(r);
  }
  r = simple(c, R.op, 9, 2, out, time);
  int nm = 0;
  if (r) {
    nm = 36 + 4 * (x16(c, r + 26) + x16(c, r + 28) + x16(c, r + 32));
    CHECK("randr.output", x32(c, r + 12) == crtc && r[24] == 0 && x16(c, r + 34) > 0 &&
          32 + 4 * x32(c, r + 4) == (uint32_t)((nm + x16(c, r + 34) + 3) & ~3), "bad GetOutputInfo");
  } else {
    CHECK("randr.output", 0, "no reply");
  }
  free(r);
  r = simple(c, R.op, 20, 2, crtc, time);
  CHECK("randr.crtc", r && x16(c, r + 16) > 0 && x16(c, r + 16) <= sw && x32(c, r + 20) && x32(c, r + 32) == out, "bad GetCrtcInfo");
  free(r);
  r = simple(c, R.op, 31, 1, c->root, 0);
  CHECK("randr.primary", r && (!x32(c, r + 8) || x32(c, r + 8) == out), "bad GetOutputPrimary");
  free(r);
  r = simple(c, R.op, 10, 1, out, 0);
  CHECK("randr.properties", r != NULL, "no ListOutputProperties");
  free(r);
  rq_begin(c, R.op, 4);
  rq32(c, c->root);
  rq16(c, 7);
  rq16(c, 0);
  rq_send(c);
  CHECK("randr.select", xt_clean(c), "errors");
  rq_begin(c, R.op, 9);
  rq32(c, 0x123);
  rq32(c, 0);
  printf("REF randr.err.output %d\n", xt_err(c, rq_send(c)) - R.error);
  rq_begin(c, R.op, 20);
  rq32(c, 0x123);
  rq32(c, 0);
  printf("REF randr.err.crtc %d\n", xt_err(c, rq_send(c)) - R.error);
  if (is_bx) {               /* the configuration cannot be changed */
    rq_begin(c, R.op, 7);
    rq32(c, c->root);
    rq16(c, 640);
    rq16(c, 480);
    rq32(c, 200);
    rq32(c, 150);
    CHECK("randr.set", xt_err(c, rq_send(c)) == 10, "SetScreenSize did not fail");
  }
}

static void t_xinerama(xc *c) {
  xext X;
  if (!xt_ext(c, "XINERAMA", &X)) {
    CHECK("xinerama.present", 0, "no XINERAMA");
    return;
  }
  unsigned char *r = simple(c, X.op, 0, 1, 0x01010101, 0);
  CHECK("xinerama.version", r && x16(c, r + 8) == 1, "bad QueryVersion");
  free(r);
  r = simple(c, X.op, 4, 0, 0, 0);
  CHECK("xinerama.active", r && x32(c, r + 8) == 1, "not active");
  free(r);
  r = simple(c, X.op, 5, 0, 0, 0);
  printf("REF xinerama %u screens, first %d %d %d %d\n", r ? x32(c, r + 8) : 0, r ? x16(c, r + 32) : 0, r ? x16(c, r + 34) : 0,
         r ? x16(c, r + 36) : 0, r ? x16(c, r + 38) : 0);
  free(r);
}

/* ---- SYNC ---- */

static xext SY;

static void s64(xc *c, int64_t v) {
  rq32(c, (uint32_t)((uint64_t)v >> 32));
  rq32(c, (uint32_t)v);
}
static void sync_counter(xc *c, int minor, uint32_t id, int64_t v) {   /* CreateCounter, SetCounter, ChangeCounter */
  rq_begin(c, SY.op, (uint8_t)minor);
  rq32(c, id);
  s64(c, v);
  rq_send(c);
}
static void sync_value(xc *c, const char *what, uint32_t id) {
  unsigned char *r = simple(c, SY.op, 5, 1, id, 0);
  printf("REF sync.%s value %d:%u\n", what, r ? (int)x32(c, r + 8) : -1, r ? x32(c, r + 12) : 0);
  free(r);
}
static void sync_alarm(xc *c, uint32_t id, uint32_t ctr, int relative, int64_t v, int test, int64_t delta) {
  rq_begin(c, SY.op, 8);
  rq32(c, id);
  rq32(c, 0x3f);
  rq32(c, ctr);
  rq32(c, (uint32_t)relative);
  s64(c, v);
  rq32(c, (uint32_t)test);
  s64(c, delta);
  rq32(c, 1);
  rq_send(c);
}
/* prints what an alarm reported and how it stands now */
static void sync_alarm_ref(xc *c, const char *what, uint32_t id) {
  unsigned char ev[32];
  xc_sync(c);
  while (xc_event(c, SY.event + 1, ev, 0))
    printf("REF sync.%s alarm event: counter %d wanted %d state %d mine %d\n", what, (int)x32(c, ev + 12), (int)x32(c, ev + 20), ev[28],
           x32(c, ev + 4) == id);
  unsigned char *r = simple(c, SY.op, 10, 1, id, 0);
  if (r)
    printf("REF sync.%s alarm now: wait %d test %u delta %d events %d state %d\n", what, (int)x32(c, r + 20), x32(c, r + 24),
           (int)x32(c, r + 32), r[36], r[37]);
  free(r);
}

static void t_sync(xc *c) {
  if (!xt_ext(c, "SYNC", &SY)) {
    CHECK("sync.present", 0, "no SYNC");
    return;
  }
  rq_begin(c, SY.op, 0);
  rq8(c, 3);
  rq8(c, 0);
  rq16(c, 0);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("sync.version", r && r[8] == 3, "bad Initialize");
  free(r);
  uint32_t k = xc_id(c), a = xc_id(c), b = xc_id(c), d = xc_id(c);
  sync_counter(c, 2, k, 5);
  sync_value(c, "create", k);
  sync_counter(c, 4, k, -7);
  sync_value(c, "change", k);
  sync_counter(c, 3, k, ((int64_t)3 << 32) | 9);
  sync_value(c, "set", k);
  sync_counter(c, 3, k, 0);
  /* comparison with a step, relative, transition */
  sync_alarm(c, a, k, 0, 10, 2, 5);
  sync_counter(c, 3, k, 9);
  sync_alarm_ref(c, "below", a);
  sync_counter(c, 3, k, 17);
  sync_alarm_ref(c, "passed", a);
  sync_alarm(c, b, k, 1, 3, 2, 0);
  sync_counter(c, 4, k, 2);
  sync_counter(c, 4, k, 1);
  sync_alarm_ref(c, "relative", b);
  sync_alarm(c, d, k, 0, 15, 1, 0);
  sync_counter(c, 3, k, 15);
  sync_counter(c, 3, k, 30);
  sync_counter(c, 3, k, 14);
  sync_alarm_ref(c, "transition", d);
  /* a true condition: Await returns at once, with its event */
  rq_begin(c, SY.op, 7);
  rq32(c, k);
  rq32(c, 0);
  s64(c, 14);
  rq32(c, 2);
  s64(c, 0);
  rq_send(c);
  xc_sync(c);
  unsigned char ev[32];
  int got = xc_event(c, SY.event, ev, 0);
  printf("REF sync.await.true event %d wait %d counter %d count %d destroyed %d\n", got, got ? (int)x32(c, ev + 12) : 0,
         got ? (int)x32(c, ev + 20) : 0, got ? x16(c, ev + 28) : 0, got ? ev[30] : 0);
  /* blocked until another client changes the counter */
  xc *o = calloc(1, sizeof *o);
  if (o && xc_open(o, c->msb) == 0) {
    rq_begin(c, SY.op, 7);
    rq32(c, k);
    rq32(c, 0);
    s64(c, 100);
    rq32(c, 0);              /* PositiveTransition */
    s64(c, 0);
    rq_send(c);
    sync_counter(c, 4, k, 1000);   /* waits behind the Await */
    sync_counter(o, 3, k, 50);
    xc_sync(o);
    sync_value(o, "blocked", k);
    sync_counter(o, 3, k, 100);
    xc_sync(o);
    xc_sync(c);
    sync_value(o, "released", k);
    got = xc_event(c, SY.event, ev, 0);
    printf("REF sync.await.block event %d wait %d counter %d\n", got, got ? (int)x32(c, ev + 12) : 0, got ? (int)x32(c, ev + 20) : 0);
    xc_close(o);
  }
  free(o);
  CHECK("sync.requests", xt_clean(c), "errors");
  rq_begin(c, SY.op, 5);
  rq32(c, 0x77);
  printf("REF sync.err.counter %d\n", xt_err(c, rq_send(c)) - SY.error);
  rq_begin(c, SY.op, 10);
  rq32(c, 0x77);
  printf("REF sync.err.alarm %d\n", xt_err(c, rq_send(c)) - SY.error);
  rq_begin(c, SY.op, 6);
  rq32(c, k);
  rq_send(c);
  sync_alarm_ref(c, "destroyed", a);
  xc_drop_events(c);
}

/* ---- main ---- */

static const struct {
  const char *name;
  void (*fn)(xc *c);
} areas[] = {
  {"shm", t_shm},
  {"xfixes", t_xfixes},
  {"damage", t_damage},
  {"shape", t_shape},
  {"xkb", t_xkb},
  {"randr", t_randr},
  {"xinerama", t_xinerama},
  {"sync", t_sync},
};

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  xc *c = calloc(1, sizeof *c);
  if (!c || xc_open(c, argc > 1 && argv[1][0] == 'B') != 0) {
    printf("FAIL connect: cannot connect to the X display\n");
    return 1;
  }
  is_bx = strncmp(c->vendor, "BX", 2) == 0;
  for (size_t i = 0; i < sizeof areas / sizeof areas[0]; i++) {
    int want = argc < 3;
    for (int k = 2; k < argc; k++)
      want |= !strcmp(argv[k], areas[i].name);
    if (want) {
      areas[i].fn(c);
      CHECK("clean", xt_clean(c), "errors left by area %s", areas[i].name);
      xc_drop_events(c);
    }
  }
  printf("ext: %d passed, %d failed\n", npass, nfail);
  return nfail ? 1 : 0;
}
