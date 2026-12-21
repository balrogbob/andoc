/* The terminal input logic that does not need a console: c_iflag translation
 * of input characters, signal characters, UTF-8 encoding, and the VMIN/VTIME
 * and O_NONBLOCK rules of raw reads, run against a scripted fake console
 * through the layer's test entry points. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

size_t __px_tty_test_translate(const struct termios *t, const unsigned *cps, size_t n, unsigned char *out);
long __px_tty_test_raw_read(const struct termios *t, int flags, int (*feed)(void *, unsigned char *, int),
                            int (*wait)(void *, unsigned), void *ctx, void *buf, size_t n);

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static volatile int got_sig;
static void on_sig(int s) { got_sig = s; }

static size_t tr(tcflag_t iflag, tcflag_t lflag, const unsigned *cps, size_t n, char *out) {
  struct termios t;
  memset(&t, 0, sizeof t);
  t.c_iflag = iflag;
  t.c_lflag = lflag;
  t.c_cc[VINTR] = 3;
  t.c_cc[VQUIT] = 28;
  t.c_cc[VSUSP] = 26;
  size_t k = __px_tty_test_translate(&t, cps, n, (unsigned char *)out);
  out[k] = 0;
  return k;
}

/* a script: chunks delivered one per pump call after the wait with the same
 * index; results of the waits */
struct script {
  const char *chunk[8];     /* chunk[i] arrives after i waits */
  int wres[8];              /* result of wait number i (1: input, 0: timeout) */
  int nwait, npump;
  unsigned last_ms[8];
};

static int s_feed(void *ctx, unsigned char *dst, int cap) {
  struct script *s = ctx;
  s->npump++;
  const char *c = s->chunk[s->nwait];
  if (!c)
    return 0;
  s->chunk[s->nwait] = NULL;
  int n = (int)strlen(c);
  if (n > cap)
    n = cap;
  memcpy(dst, c, (size_t)n);
  return n;
}

static int s_wait(void *ctx, unsigned ms) {
  struct script *s = ctx;
  if (s->nwait < 8)
    s->last_ms[s->nwait] = ms;
  int r = s->wres[s->nwait < 8 ? s->nwait : 7];
  s->nwait++;
  if (r == 0 && ms != 0xFFFFFFFFu)
    usleep(ms * 1000u);
  return r;
}

static long rr(unsigned vmin, unsigned vtime, int flags, struct script *s, char *out, size_t n, long *ms) {
  struct termios t;
  memset(&t, 0, sizeof t);
  t.c_cc[VMIN] = (cc_t)vmin;
  t.c_cc[VTIME] = (cc_t)vtime;
  long t0 = now_ms();
  long r = __px_tty_test_raw_read(&t, flags, s_feed, s_wait, s, out, n);
  if (ms)
    *ms = now_ms() - t0;
  if (r >= 0)
    out[r] = 0;
  return r;
}

int main(void) {
  char out[64];
  unsigned a[] = {'a', '\r', 'b', '\n', 'c'};
  CHECK(tr(ICRNL, 0, a, 5, out) == 5 && !strcmp(out, "a\nb\nc"), "ICRNL");
  CHECK(tr(0, 0, a, 5, out) == 5 && !strcmp(out, "a\rb\nc"), "no ICRNL");
  CHECK(tr(INLCR, 0, a, 5, out) == 5 && !strcmp(out, "a\rb\rc"), "INLCR");
  CHECK(tr(IGNCR, 0, a, 5, out) == 4 && !strcmp(out, "ab\nc"), "IGNCR");
  unsigned hi[] = {0xE9, 0x20AC, 0x1F600, 'z'};
  CHECK(tr(0, 0, hi, 4, out) == 2 + 3 + 4 + 1 && !strcmp(out, "\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80z"), "UTF-8");
  CHECK(tr(ISTRIP, 0, hi, 1, out) == 1 && out[0] == 0x69, "ISTRIP");
  signal(SIGINT, on_sig);
  signal(SIGQUIT, on_sig);
  got_sig = 0;
  unsigned c3[] = {'x', 3, 'y'};
  CHECK(tr(0, ISIG, c3, 3, out) == 2 && !strcmp(out, "xy") && got_sig == SIGINT, "ISIG: ^C is SIGINT");
  got_sig = 0;
  CHECK(tr(0, 0, c3, 3, out) == 3 && out[1] == 3 && got_sig == 0, "no ISIG: ^C is a byte");
  unsigned c28[] = {28};
  CHECK(tr(0, ISIG, c28, 1, out) == 0 && got_sig == SIGQUIT, "ISIG: ^\\ is SIGQUIT");

  struct script s;
  char buf[64];
  long ms;

  /* VMIN=1 VTIME=0: block for the first bytes, return what is there */
  memset(&s, 0, sizeof s);
  s.chunk[1] = "abc";
  s.wres[0] = 1;
  CHECK(rr(1, 0, 0, &s, buf, 10, &ms) == 3 && !strcmp(buf, "abc") && s.nwait == 1 && s.last_ms[0] == 0xFFFFFFFFu,
        "VMIN=1: waits without timeout, returns what came");
  /* VMIN=4: keep waiting until four bytes */
  memset(&s, 0, sizeof s);
  s.chunk[1] = "ab";
  s.chunk[2] = "cd";
  s.chunk[3] = "ef";
  s.wres[0] = s.wres[1] = s.wres[2] = 1;
  long r = rr(4, 0, 0, &s, buf, 10, &ms);
  CHECK(r == 6 || r == 4, "VMIN=4 returns >= 4");
  CHECK(r >= 4 && s.nwait == 2, "VMIN=4 needed two waits");
  /* VMIN larger than the buffer: n bytes are enough */
  memset(&s, 0, sizeof s);
  s.chunk[1] = "wxyz";
  s.wres[0] = 1;
  CHECK(rr(10, 0, 0, &s, buf, 2, &ms) == 2 && !strcmp(buf, "wx"), "VMIN > n");
  /* VMIN=0 VTIME=0: poll, never waits */
  memset(&s, 0, sizeof s);
  CHECK(rr(0, 0, 0, &s, buf, 10, &ms) == 0 && s.nwait == 0, "VMIN=0 VTIME=0 returns 0 at once");
  memset(&s, 0, sizeof s);
  s.chunk[0] = "q";
  CHECK(rr(0, 0, 0, &s, buf, 10, &ms) == 1 && buf[0] == 'q', "VMIN=0 VTIME=0 returns data");
  /* O_NONBLOCK */
  memset(&s, 0, sizeof s);
  errno = 0;
  CHECK(rr(1, 0, O_NONBLOCK, &s, buf, 10, &ms) == -1 && errno == EAGAIN && s.nwait == 0, "O_NONBLOCK: EAGAIN");
  memset(&s, 0, sizeof s);
  s.chunk[0] = "hi";
  CHECK(rr(5, 0, O_NONBLOCK, &s, buf, 10, &ms) == 2, "O_NONBLOCK: data wins over VMIN");
  /* VMIN=0 VTIME=2: a 200 ms timer from the start of the read */
  memset(&s, 0, sizeof s);
  s.wres[0] = 0;
  CHECK(rr(0, 2, 0, &s, buf, 10, &ms) == 0 && s.nwait == 1 && s.last_ms[0] <= 200 && s.last_ms[0] >= 150 &&
            ms >= 190 && ms < 1500,
        "VMIN=0 VTIME=2: total timer");
  memset(&s, 0, sizeof s);
  s.chunk[1] = "k";
  s.wres[0] = 1;
  CHECK(rr(0, 2, 0, &s, buf, 10, &ms) == 1 && buf[0] == 'k', "VMIN=0 VTIME=2: data ends the wait");
  /* VMIN=3 VTIME=1: no byte yet waits forever; after a byte the inter-byte timer runs */
  memset(&s, 0, sizeof s);
  s.chunk[1] = "p";
  s.wres[0] = 1;
  s.wres[1] = 0;
  CHECK(rr(3, 1, 0, &s, buf, 10, &ms) == 1 && buf[0] == 'p', "VMIN=3 VTIME=1: one byte, then the timer");
  CHECK(s.last_ms[0] == 0xFFFFFFFFu && s.last_ms[1] <= 100 && s.last_ms[1] >= 60, "first wait infinite, second ~100 ms");
  /* the timer restarts with every byte */
  memset(&s, 0, sizeof s);
  s.chunk[1] = "1";
  s.chunk[2] = "2";
  s.wres[0] = s.wres[1] = 1;
  s.wres[2] = 0;
  r = rr(5, 1, 0, &s, buf, 10, &ms);
  CHECK(r == 2 && !strcmp(buf, "12") && s.nwait == 3 && s.last_ms[2] >= 60, "inter-byte timer restarts");
  DONE();
}
