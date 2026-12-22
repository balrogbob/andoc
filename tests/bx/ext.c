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

/* ---- main ---- */

static const struct {
  const char *name;
  void (*fn)(xc *c);
} areas[] = {
  {"shm", t_shm},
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
