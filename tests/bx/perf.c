/* perf.c - BX throughput: perf.exe [frames [shm|render]]
 *
 * Draws full 1280x800 ZPixmap frames into a window the way an
 * image-pushing client does (PutImage in 48-row bands, one round trip per
 * frame) and reports MB/s and frames per second; with "shm", the same frames
 * with one MIT-SHM PutImage each; with "render", glyphs per second (text in
 * lines of 80 a8 glyphs of 8x14) and megapixels per second of 256x256
 * composites. Informational: it prints
 * "perf: ..." and always exits 0 when it could run. */
#include "xtest.h"
#include <sys/ipc.h>
#include <sys/shm.h>

static uint32_t rpic(xc *c, xext *e, uint32_t d, uint32_t fmt) {
  uint32_t p = xc_id(c);
  rq_begin(c, e->op, 4);
  rq32(c, p);
  rq32(c, d);
  rq32(c, fmt);
  rq32(c, 0);
  rq_send(c);
  return p;
}

static void render_perf(xc *c, uint32_t w, int n) {
  xext e;
  uint32_t fargb = 0, frgb = 0, fa8 = 0;
  if (!xt_ext(c, "RENDER", &e)) {
    printf("perf: no RENDER\n");
    return;
  }
  rq_begin(c, e.op, 1);
  unsigned char *r = xc_reply(c, rq_send(c));
  for (uint32_t i = 0; r && i < x32(c, r + 8); i++) {
    unsigned char *p = r + 32 + 28 * i;
    if (p[5] == 32 && x16(c, p + 22))
      fargb = x32(c, p);
    if (p[5] == 24 && x16(c, p + 8) == 16)
      frgb = x32(c, p);
    if (p[5] == 8 && !x16(c, p + 10))
      fa8 = x32(c, p);
  }
  free(r);
  enum { S = 256 };
  static uint32_t px[S * S];
  for (int i = 0; i < S * S; i++) {
    uint32_t a = (uint32_t)i * 2654435761u >> 24;
    px[i] = a << 24 | (a / 2) << 16 | (a / 3) << 8 | a / 4;
  }
  uint32_t pm = xt_pixmap(c, 32, S, S), a8 = xt_pixmap(c, 8, S, S);
  uint32_t half = xt_pixmap(c, 32, S, S / 2), gc = xc_id(c);   /* the whole is too much for one request */
  xc_create_gc(c, gc, pm, 0, NULL);
  xt_put(c, half, 32, px, S, S / 2);
  for (uint32_t i = 0; i < 2; i++) {
    rq_begin(c, 62, 0);
    rq32(c, half);
    rq32(c, pm);
    rq32(c, gc);
    rq32(c, 0);
    rq32(c, i * (S / 2) << 16);
    rq32(c, S | (S / 2) << 16);
    rq_send(c);
  }
  uint32_t src = rpic(c, &e, pm, fargb), mask = rpic(c, &e, a8, fa8), scaled = rpic(c, &e, pm, fargb), dst = rpic(c, &e, w, frgb);
  uint32_t solid = xc_id(c), grad = xc_id(c), gs = xc_id(c);
  rq_begin(c, e.op, 33);
  rq32(c, solid);
  rq32(c, 0);
  rq32(c, 0xffff0000u);
  rq_send(c);
  rq_begin(c, e.op, 34);
  static const uint32_t g[] = {0, 0, S << 16, S << 16, 2, 0, 65536, 0x0000ffff, 0xffff0000u, 0xffff0000u, 0xffffffffu};
  rq32(c, grad);
  for (int i = 0; i < 11; i++)
    rq32(c, g[i]);
  rq_send(c);
  rq_begin(c, e.op, 28);
  static const uint32_t m[] = {40000, 0, 0, 0, 40000, 0, 0, 0, 65536};
  rq32(c, scaled);
  for (int i = 0; i < 9; i++)
    rq32(c, m[i]);
  rq_send(c);
  rq_begin(c, e.op, 30);
  rq32(c, scaled);
  rq16(c, 8);
  rq16(c, 0);
  rqbytes(c, "bilinear", 8);
  rq_send(c);
  static const struct {
    const char *name;
    int op, s, m;
  } t[] = {{"Src", 1, 0, 0}, {"Over", 3, 0, 0}, {"Over with an a8 mask", 3, 0, 1}, {"Over scaled bilinear", 3, 1, 0}, {"linear gradient", 1, 2, 0}};
  for (size_t k = 0; k < sizeof t / sizeof t[0]; k++) {
    rq_begin(c, e.op, 8);
    rq8(c, 1);
    rq8(c, 0);
    rq16(c, 0);
    rq32(c, src);
    rq32(c, 0);
    rq32(c, mask);
    rq32(c, 0);
    rq32(c, 0);
    rq32(c, 0);
    rq32(c, S | S << 16);
    rq_send(c);
    xc_sync(c);
    double t0 = xc_now();
    for (int i = 0; i < n; i++) {
      rq_begin(c, e.op, 8);
      rq8(c, (uint32_t)t[k].op);
      rq8(c, 0);
      rq16(c, 0);
      rq32(c, t[k].s == 0 ? src : t[k].s == 1 ? scaled : grad);
      rq32(c, t[k].m ? mask : 0);
      rq32(c, dst);
      rq32(c, 0);
      rq32(c, 0);
      rq16(c, (uint32_t)(i % 4 * S));
      rq16(c, (uint32_t)(i % 3 * S));
      rq32(c, S | S << 16);
      rq_send(c);
      if (i % 64 == 63)
        xc_sync(c);
    }
    xc_sync(c);
    double dt = xc_now() - t0;
    printf("perf: RENDER %s: %.0f Mpixel/s\n", t[k].name, (double)n * S * S / 1e6 / dt);
  }
  rq_begin(c, e.op, 17);
  rq32(c, gs);
  rq32(c, fa8);
  rq_send(c);
  rq_begin(c, e.op, 20);
  rq32(c, gs);
  rq32(c, 64);
  for (uint32_t i = 0; i < 64; i++)
    rq32(c, i);
  for (int i = 0; i < 64; i++) {
    rq16(c, 8);
    rq16(c, 14);
    rq16(c, 0);
    rq16(c, 11);
    rq16(c, 8);
    rq16(c, 0);
  }
  for (int i = 0; i < 64 * 8 * 14; i++)   /* a third of the pixels inked, as in text */
    rq8(c, i * 7 % 11 < 4 ? (uint32_t)(i * 37 & 255) | 1 : 0);
  rq_send(c);
  xc_sync(c);
  for (int k = 0; k < 2; k++) {
    int lines = n * 40;
    double t0 = xc_now();
    for (int i = 0; i < lines; i++) {
      rq_begin(c, e.op, 23);
      rq8(c, 3);
      rq8(c, 0);
      rq16(c, 0);
      rq32(c, solid);
      rq32(c, dst);
      rq32(c, k ? fa8 : 0);
      rq32(c, gs);
      rq32(c, 0);
      rq8(c, 80);
      rq8(c, 0);
      rq16(c, 0);
      rq16(c, 10);
      rq16(c, (uint32_t)(20 + i % 50 * 15));
      for (int j = 0; j < 80; j++)
        rq8(c, (uint32_t)((i + j) & 63));
      rq_send(c);
      if (i % 256 == 255)
        xc_sync(c);
    }
    xc_sync(c);
    double dt = xc_now() - t0;
    printf("perf: RENDER glyphs%s: %.1f million/s\n", k ? " with a mask format" : "", lines * 80 / 1e6 / dt);
  }
  xt_clean(c);
}

int main(int argc, char **argv) {
  int frames = argc > 1 ? atoi(argv[1]) : 60;
  const int W = 1280, H = 800, BAND = 48;   /* 1280x48x4 bytes stays under the 256 KiB request limit */
  xc c;
  if (xc_open(&c, 0) != 0) {
    printf("perf: cannot connect\n");
    return 1;
  }
  uint32_t w = xc_id(&c), gc = xc_id(&c);
  uint32_t vals[] = {0, 1};   /* background pixel, override-redirect */
  xc_create_window(&c, w, c.root, 0, 0, W, H, 0, 1, 0x2 | 0x200, vals);
  xc_simple(&c, 8, w);
  xc_create_gc(&c, gc, w, 0, NULL);
  xc_sync(&c);
  if (argc > 2 && !strcmp(argv[2], "render")) {
    render_perf(&c, w, frames);
    return 0;
  }
  /* two precomputed frames, alternated, so that the client's own work is
   * only the copying into requests */
  size_t fbytes = (size_t)W * H * 4;
  unsigned char *img = malloc(fbytes * 2);
  if (!img)
    return 1;
  for (size_t i = 0; i < (size_t)W * H * 2; i++) {
    uint32_t v = (uint32_t)i * 2654435761u;
    img[i * 4] = (unsigned char)v;
    img[i * 4 + 1] = (unsigned char)(v >> 8);
    img[i * 4 + 2] = (unsigned char)(v >> 16);
    img[i * 4 + 3] = 0;
  }
  int shm = argc > 2 && !strcmp(argv[2], "shm");
  xext e;
  uint32_t seg = xc_id(&c);
  if (shm) {
    int id = shmget(IPC_PRIVATE, fbytes * 2, IPC_CREAT | 0600);
    unsigned char *m = shmat(id, NULL, 0);
    if (!xt_ext(&c, "MIT-SHM", &e) || m == (void *)-1) {
      printf("perf: no MIT-SHM\n");
      return 1;
    }
    memcpy(m, img, fbytes * 2);
    rq_begin(&c, e.op, 1);
    rq32(&c, seg);
    rq32(&c, (uint32_t)id);
    rq32(&c, 0);
    rq_send(&c);
    xc_sync(&c);
    shmctl(id, IPC_RMID, NULL);
  }
  double t0 = xc_now();
  for (int f = 0; f < frames; f++) {
    const unsigned char *frame = img + (f & 1) * fbytes;
    if (shm) {
      rq_begin(&c, e.op, 3);
      rq32(&c, w);
      rq32(&c, gc);
      rq16(&c, (uint32_t)W);
      rq16(&c, (uint32_t)H);
      rq32(&c, 0);
      rq16(&c, (uint32_t)W);
      rq16(&c, (uint32_t)H);
      rq32(&c, 0);
      rq8(&c, 24);
      rq8(&c, 2);
      rq16(&c, 0);
      rq32(&c, seg);
      rq32(&c, (uint32_t)((f & 1) * fbytes));
      rq_send(&c);
      xc_sync(&c);
      continue;
    }
    for (int y = 0; y < H; y += BAND) {
      int h = H - y < BAND ? H - y : BAND;
      rq_begin(&c, 72, 2);
      rq32(&c, w);
      rq32(&c, gc);
      rq16(&c, (uint32_t)W);
      rq16(&c, (uint32_t)h);
      rq16(&c, 0);
      rq16(&c, (uint32_t)y);
      rq8(&c, 0);
      rq8(&c, 24);
      rq16(&c, 0);
      rqbytes(&c, frame + (size_t)y * W * 4, (size_t)W * h * 4);
      rq_send(&c);
    }
    xc_sync(&c);
  }
  double dt = xc_now() - t0;
  double mb = (double)W * H * 4 * frames / 1e6;
  printf("perf: %s %d frames %dx%d in %.2f s: %.0f MB/s, %.1f fps (errors %d)\n", shm ? "MIT-SHM" : "PutImage", frames, W, H, dt, mb / dt, frames / dt,
         c.nerr);
  return 0;
}
