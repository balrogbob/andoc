/* Bulk transfers: 4 MiB each way over TCP and over an emulated AF_UNIX pair
 * (blocking threads, and a single-threaded non-blocking poll loop),
 * EPIPE with MSG_NOSIGNAL, a wrong-secret AF_UNIX connection is dropped,
 * ancillary data is refused. */
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include "px_check.h"

#define TOTAL (4u << 20)

static uint32_t next(uint32_t *s) {
  *s = *s * 1103515245u + 12345u;
  return *s >> 8;
}

static void *writer(void *arg) {
  int fd = *(int *)arg;
  uint32_t seed = 7;
  unsigned char buf[16384];
  size_t left = TOTAL;
  while (left) {
    size_t n = left < sizeof buf ? left : sizeof buf;
    for (size_t i = 0; i < n; i++)
      buf[i] = (unsigned char)next(&seed);
    size_t o = 0;
    while (o < n) {
      ssize_t w = write(fd, buf + o, n - o);
      if (w <= 0)
        return (void *)1;
      o += (size_t)w;
    }
    left -= n;
  }
  shutdown(fd, SHUT_WR);
  return NULL;
}

static int read_check(int fd) {
  uint32_t seed = 7;
  unsigned char buf[10000];
  size_t total = 0;
  ssize_t n;
  while ((n = read(fd, buf, sizeof buf)) > 0) {
    for (ssize_t i = 0; i < n; i++)
      if (buf[i] != (unsigned char)next(&seed))
        return -1;
    total += (size_t)n;
  }
  return total == TOTAL ? 0 : -2;
}

static int pair_tcp(int sv[2]) {
  int l = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  bind(l, (struct sockaddr *)&a, sizeof a);
  listen(l, 1);
  socklen_t al = sizeof a;
  getsockname(l, (struct sockaddr *)&a, &al);
  sv[0] = socket(AF_INET, SOCK_STREAM, 0);
  if (connect(sv[0], (struct sockaddr *)&a, sizeof a) < 0)
    return -1;
  sv[1] = accept(l, NULL, NULL);
  close(l);
  return sv[1] < 0 ? -1 : 0;
}

static void transfer(const char *name, int sv[2]) {
  pthread_t th;
  pthread_create(&th, NULL, writer, &sv[0]);
  int r = read_check(sv[1]);
  void *wr = (void *)9;
  pthread_join(th, &wr);
  char msg[80];
  snprintf(msg, sizeof msg, "%s: 4 MiB intact (reader %d, writer %p)", name, r, wr);
  CHECK(r == 0 && wr == NULL, msg);
  close(sv[0]);
  close(sv[1]);
}

/* one thread, both ends non-blocking, a poll loop */
static void poll_loop(const char *name, int sv[2]) {
  fcntl(sv[0], F_SETFL, O_NONBLOCK);
  fcntl(sv[1], F_SETFL, O_NONBLOCK);
  uint32_t wseed = 7, rseed = 7;
  size_t sent = 0, got = 0;
  unsigned char wbuf[8192];
  size_t wlen = 0, woff = 0;
  int shut = 0, bad = 0, spins = 0;
  while (got < TOTAL && spins < 200000) {
    struct pollfd pf[2] = {{sv[0], (short)(sent < TOTAL || woff < wlen ? POLLOUT : 0), 0}, {sv[1], POLLIN, 0}};
    int r = poll(pf, 2, 5000);
    if (r <= 0)
      break;
    spins++;
    if (pf[0].revents & POLLOUT) {
      if (woff == wlen && sent < TOTAL) {
        wlen = TOTAL - sent < sizeof wbuf ? TOTAL - sent : sizeof wbuf;
        for (size_t i = 0; i < wlen; i++)
          wbuf[i] = (unsigned char)next(&wseed);
        woff = 0;
        sent += wlen;
      }
      ssize_t w = write(sv[0], wbuf + woff, wlen - woff);
      if (w > 0)
        woff += (size_t)w;
      else if (w < 0 && errno != EAGAIN)
        bad = 1;
      if (sent >= TOTAL && woff == wlen && !shut) {
        shutdown(sv[0], SHUT_WR);
        shut = 1;
      }
    }
    if (pf[1].revents & POLLIN) {
      unsigned char rb[6000];
      ssize_t n = read(sv[1], rb, sizeof rb);
      if (n > 0) {
        for (ssize_t i = 0; i < n; i++)
          if (rb[i] != (unsigned char)next(&rseed))
            bad = 1;
        got += (size_t)n;
      } else if (n == 0) {
        break;
      }
    }
  }
  char msg[80];
  snprintf(msg, sizeof msg, "%s: poll loop moved 4 MiB (%zu, bad=%d)", name, got, bad);
  CHECK(got == TOTAL && !bad, msg);
  close(sv[0]);
  close(sv[1]);
}

int main(void) {
  int sv[2];
  CHECK(pair_tcp(sv) == 0, "tcp pair");
  transfer("tcp", sv);
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "unix pair");
  transfer("unix", sv);
  CHECK(pair_tcp(sv) == 0, "tcp pair 2");
  poll_loop("tcp", sv);
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "unix pair 2");
  poll_loop("unix", sv);

  /* EPIPE: writing to a socket whose peer is gone */
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "pair for EPIPE");
  close(sv[1]);
  int got_epipe = 0;
  for (int i = 0; i < 20 && !got_epipe; i++) {
    ssize_t w = send(sv[0], "x", 1, MSG_NOSIGNAL);
    if (w < 0 && (errno == EPIPE || errno == ECONNRESET))
      got_epipe = 1;
    else {
      struct timespec ts = {0, 20000000};
      nanosleep(&ts, NULL);
    }
  }
  CHECK(got_epipe, "send to a closed peer fails (EPIPE/ECONNRESET)");
  close(sv[0]);

  /* ancillary data is not supported */
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "pair for cmsg");
  char cbuf[CMSG_SPACE(sizeof(int))];
  struct iovec iv = {"x", 1};
  struct msghdr mh;
  memset(&mh, 0, sizeof mh);
  mh.msg_iov = &iv;
  mh.msg_iovlen = 1;
  mh.msg_control = cbuf;
  mh.msg_controllen = sizeof cbuf;
  CHECK(sendmsg(sv[0], &mh, 0) < 0 && errno == ENOTSUP, "SCM_RIGHTS is ENOTSUP (documented)");
  close(sv[0]);
  close(sv[1]);

  /* a connection to the hidden TCP port without the secret is dropped */
  unlink("px_bulk.sock");
  int l = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un ua;
  memset(&ua, 0, sizeof ua);
  ua.sun_family = AF_UNIX;
  strcpy(ua.sun_path, "px_bulk.sock");
  CHECK(bind(l, (struct sockaddr *)&ua, sizeof ua) == 0 && listen(l, 4) == 0, "unix listener");
  FILE *f = fopen("px_bulk.sock", "rb");
  int port = 0;
  if (f) {
    char line[64];
    fgets(line, sizeof line, f);
    if (fgets(line, sizeof line, f))
      port = atoi(line);
    fclose(f);
  }
  CHECK(port > 0, "socket file holds a port");
  int evil = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in ia;
  memset(&ia, 0, sizeof ia);
  ia.sin_family = AF_INET;
  ia.sin_port = htons((uint16_t)port);
  ia.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  CHECK(connect(evil, (struct sockaddr *)&ia, sizeof ia) == 0, "raw TCP connect to the hidden port");
  char junk[20] = "not the secret.....";
  write(evil, junk, 20);
  int good = socket(AF_UNIX, SOCK_STREAM, 0);
  CHECK(connect(good, (struct sockaddr *)&ua, sizeof ua) == 0, "legitimate connect");
  int acc = accept(l, NULL, NULL);
  CHECK(acc >= 0, "accept skips the intruder");
  write(good, "ok", 2);
  char b[4];
  CHECK(read(acc, b, 2) == 2 && !memcmp(b, "ok", 2), "the accepted socket is the legitimate one");
  char eb[4];
  CHECK(read(evil, eb, 1) == 0 || errno == ECONNRESET, "the intruder was closed");
  close(l);
  unlink("px_bulk.sock");
  DONE();
}
