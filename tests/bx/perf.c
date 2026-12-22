/* perf.c - BX throughput: perf.exe [frames [shm]]
 *
 * Draws full 1280x800 ZPixmap frames into a window the way an
 * image-pushing client does (PutImage in 48-row bands, one round trip per
 * frame) and reports MB/s and frames per second; with "shm", the same frames
 * with one MIT-SHM PutImage each. Informational: it prints
 * "perf: ..." and always exits 0 when it could run. */
#include "xtest.h"
#include <sys/ipc.h>
#include <sys/shm.h>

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
