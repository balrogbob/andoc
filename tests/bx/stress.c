/* stress.c - BX robustness: stress.exe
 *
 * Many connections, clients that send garbage, lie about lengths, never
 * read their replies, connections from several threads at once; after each
 * the server must still answer a fresh client. Also run natively against
 * the reference server. Prints "ok"/"FAIL" lines and "stress: N passed,
 * M failed". */
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include "xproto.h"

static int npass, nfail;
#define CHECK(name, cond, ...)   \
  do {                           \
    if (cond) {                  \
      npass++;                   \
      printf("ok %s\n", name);   \
    } else {                     \
      nfail++;                   \
      printf("FAIL %s: ", name); \
      printf(__VA_ARGS__);       \
      printf("\n");              \
    }                            \
  } while (0)

/* a fresh client is served (a server busy with a huge drawing request from
 * the garbage gets up to 30 seconds) */
static int alive(void) {
  xc c;
  int k = -1;
  for (int i = 0; i < 6 && k == -1; i++) {
    k = xc_open(&c, 0);
    if (k == -1)
      xc_close(&c);
  }
  if (k != 0) {
    printf("  (connect: %d%s)\n", k, k == -2 ? ", setup refused" : "");
    xc_close(&c);
    return 0;
  }
  int ok = xc_sync(&c) == 0;
  if (!ok)
    printf("  (no reply)\n");
  xc_close(&c);
  return ok;
}

static void *thread_client(void *arg) {
  int *res = arg;
  xc c;
  if (xc_open(&c, (*res) & 1) != 0) {
    *res = -1;
    return NULL;
  }
  int ok = 1;
  for (int i = 0; i < 200 && ok; i++) {
    char name[32];
    snprintf(name, sizeof name, "BX_STRESS_%d", i % 17);
    uint32_t a = xc_intern(&c, name, 0);
    ok = a != 0 && a != 0xffffffffu;
  }
  xc_close(&c);
  *res = ok ? 1 : 0;
  return NULL;
}

int main(void) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  CHECK("stress.alive", alive(), "no server");

  /* 100 connections open at once, then all closed */
  xc *many = calloc(100, sizeof *many);
  int opened = 0;
  for (int i = 0; i < 100; i++)
    if (xc_open(&many[i], i & 1) == 0)
      opened++;
  int synced = 0;
  for (int i = 0; i < 100; i++)
    if (many[i].fd >= 0 && xc_sync(&many[i]) == 0)
      synced++;
  for (int i = 0; i < 100; i++)
    xc_close(&many[i]);
  free(many);
  CHECK("stress.100_connections", opened == 100 && synced == 100, "opened %d synced %d", opened, synced);
  CHECK("stress.alive_after_many", alive(), "server gone");

  /* a bad setup byte order: the server answers Failed or closes */
  {
    xc c;
    memset(&c, 0, sizeof c);
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    const char *d = getenv("DISPLAY");
    snprintf(sa.sun_path, sizeof sa.sun_path, "/tmp/.X11-unix/X%d", d && strrchr(d, ':') ? atoi(strrchr(d, ':') + 1) : 0);
    c.fd = socket(AF_UNIX, SOCK_STREAM, 0);
    int ok = 0;
    if (c.fd >= 0 && connect(c.fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
      unsigned char h[12] = {'Q', 0, 11, 0};
      xc_write_all(&c, h, 12);
      unsigned char r[8];
      ok = xc_read_all(&c, r, 8, 5000) < 0 || r[0] == 0;
    }
    if (c.fd >= 0)
      close(c.fd);
    CHECK("stress.bad_byte_order", ok, "accepted");
  }
  CHECK("stress.alive_after_bad_setup", alive(), "server gone");

  /* garbage requests */
  {
    xc c;
    if (xc_open(&c, 0) == 0) {
      /* random requests: random opcodes (core, extension and unused) with
       * random lengths and contents; requests that change global state
       * (grabs, access control, the keymap, font path, close-down) are left
       * out so that the server stays usable for the next checks */
      static const unsigned char unsafe[] = {36, 51, 100, 102, 105, 107, 109, 111, 112, 113, 116, 118};
      unsigned char junk[8192];
      size_t o = 0;
      uint32_t s = 12345;
      while (o + 4 * 65 < sizeof junk) {
        s = s * 1103515245u + 12345u;
        unsigned char op = (unsigned char)(s >> 16);
        int bad = 0;
        for (size_t k = 0; k < sizeof unsafe; k++)
          bad |= op == unsafe[k];
        if (bad || op >= 128)
          continue;
        s = s * 1103515245u + 12345u;
        int words = 1 + (int)((s >> 16) % 64);
        junk[o] = op;
        for (int k = 1; k < words * 4; k++) {
          s = s * 1103515245u + 12345u;
          junk[o + k] = (unsigned char)(s >> 16);
        }
        w16(&c, junk + o + 2, (uint32_t)words);
        o += (size_t)words * 4;
      }
      xc_write_all(&c, junk, o);
      unsigned char *r = NULL;
      double t0 = xc_now();
      while (xc_now() - t0 < 2 && xc_read_one(&c, &r, 500) >= 0) {
        free(r);
        r = NULL;
      }
      xc_close(&c);
    }
    CHECK("stress.garbage", alive(), "server gone after garbage");
  }

  /* a length that claims more than is sent, then the client goes */
  {
    xc c;
    if (xc_open(&c, 0) == 0) {
      unsigned char h[8] = {72, 2, 0xff, 0xff, 0, 0, 0, 0};
      xc_write_all(&c, h, 8);
      xc_close(&c);
    }
    CHECK("stress.short_request", alive(), "server gone");
  }

  /* zero length without BIG-REQUESTS: BadLength and the connection closes */
  {
    xc c;
    int closed = 0;
    if (xc_open(&c, 0) == 0) {
      unsigned char h[8] = {8, 0, 0, 0, 0, 0, 0, 0};
      xc_write_all(&c, h, 8);
      unsigned char *r = NULL;
      double t0 = xc_now();
      while (xc_now() - t0 < 3) {
        int k = xc_read_one(&c, &r, 1000);
        if (k < 0) {
          closed = 1;
          break;
        }
        free(r);
        r = NULL;
      }
      xc_close(&c);
    }
    CHECK("stress.zero_length", closed && alive(), "connection not closed");
  }

  /* a client that never reads: 20000 requests with replies */
  {
    xc c, d;
    int ok = 0;
    if (xc_open(&c, 0) == 0 && xc_open(&d, 0) == 0) {
      for (int i = 0; i < 20000; i++) {
        rq_begin(&c, 43, 0);
        rq_send(&c);
      }
      ok = xc_sync(&d) == 0;   /* another client is still served */
      xc_close(&d);
      xc_close(&c);
    }
    CHECK("stress.unread_replies", ok && alive(), "server stuck");
  }

  /* a stream of slow requests without replies, written as libxcb does it:
   * non-blocking, and poll() for both directions when the queue is full */
  {
    xc c;
    int ok = 0, full = 0;
    if (xc_open(&c, 0) == 0) {
      uint32_t pm = xc_id(&c), gc = xc_id(&c);
      rq_begin(&c, 53, 24);
      rq32(&c, pm);
      rq32(&c, c.root);
      rq16(&c, 512);
      rq16(&c, 512);
      rq_send(&c);
      xc_create_gc(&c, gc, pm, 0, NULL);
      ok = xc_sync(&c) == 0;
      static unsigned char rects[12 + 8 * 2000];   /* PolyFillRectangle, 60x60 each */
      rects[0] = 70;
      w16(&c, rects + 2, sizeof rects / 4);
      w32(&c, rects + 4, pm);
      w32(&c, rects + 8, gc);
      for (int i = 0; i < 2000; i++) {
        w16(&c, rects + 12 + 8 * i, (uint32_t)(i % 400));
        w16(&c, rects + 14 + 8 * i, (uint32_t)(i % 300));
        w16(&c, rects + 16 + 8 * i, 60);
        w16(&c, rects + 18 + 8 * i, 60);
      }
      fcntl(c.fd, F_SETFL, O_NONBLOCK);
      for (int i = 0; i < 1000 && ok; i++)
        for (size_t o = 0; o < sizeof rects && ok;) {
          long k = write(c.fd, rects + o, sizeof rects - o);
          if (k > 0) {
            o += (size_t)k;
          } else {
            struct pollfd pf = {c.fd, POLLIN | POLLOUT, 0};
            full++;
            /* a wake-up that is missed shows as a wait for the whole time */
            double t0 = xc_now();
            ok = errno == EAGAIN && poll(&pf, 1, 10000) > 0 && xc_now() - t0 < 9;
          }
        }
      fcntl(c.fd, F_SETFL, 0);
      c.seq = (uint16_t)(c.seq + 1000);
      ok = ok && xc_sync(&c) == 0;
      xc_close(&c);
    }
    CHECK("stress.full_queue", ok, "stuck after the queue was full %d times", full);
  }

  /* connections from 8 threads at once */
  {
    pthread_t th[8];
    int res[8];
    for (int i = 0; i < 8; i++) {
      res[i] = i;
      pthread_create(&th[i], NULL, thread_client, &res[i]);
    }
    int good = 0;
    for (int i = 0; i < 8; i++) {
      pthread_join(th[i], NULL);
      good += res[i] == 1;
    }
    CHECK("stress.threads", good == 8, "%d of 8 threads ok", good);
  }

  /* resources of a closed client are freed: its ids can be reused by the
   * next client with the same base (BX) without BadIDChoice */
  {
    int ok = 1;
    for (int round = 0; round < 50 && ok; round++) {
      xc c;
      int k = xc_open(&c, 0);
      if (k != 0) {
        printf("  (round %d: connect %d errno %d)\n", round, k, errno);
        xc_close(&c);
        ok = 0;
        break;
      }
      uint32_t pm = xc_id(&c);
      rq_begin(&c, 53, 24);
      rq32(&c, pm);
      rq32(&c, c.root);
      rq16(&c, 256);
      rq16(&c, 256);
      rq_send(&c);
      uint32_t w = xc_id(&c);
      xc_create_window(&c, w, c.root, 0, 0, 10, 10, 0, 1, 0, NULL);
      ok = xc_sync(&c) == 0 && c.nerr == 0;
      if (!ok)
        printf("  (round %d: %d errors, first %d)\n", round, c.nerr, c.nerr ? c.err[0].code : 0);
      xc_close(&c);
    }
    CHECK("stress.reconnect_cycles", ok && alive(), "failed");
  }

  /* leave a connection with unread output open at exit */
  xc *last = calloc(1, sizeof *last);
  if (xc_open(last, 0) == 0)
    for (int i = 0; i < 100; i++) {
      rq_begin(last, 43, 0);
      rq_send(last);
    }
  printf("stress: %d passed, %d failed\n", npass, nfail);
  return nfail ? 1 : 0;
}
