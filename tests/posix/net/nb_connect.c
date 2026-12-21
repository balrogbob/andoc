/* Non-blocking connect + poll, SO_ERROR after a refused connect, accept
 * with O_NONBLOCK, UDP sendto/recvfrom, poll on a listener. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

static double now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int main(void) {
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int l = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
  CHECK(bind(l, (struct sockaddr *)&a, sizeof a) == 0, "bind");
  CHECK(listen(l, 8) == 0, "listen");
  socklen_t al = sizeof a;
  getsockname(l, (struct sockaddr *)&a, &al);

  /* nothing to accept yet */
  CHECK(accept(l, NULL, NULL) < 0 && errno == EAGAIN, "accept on empty queue: EAGAIN");
  struct pollfd pl = {l, POLLIN, 0};
  double t0 = now();
  CHECK(poll(&pl, 1, 150) == 0, "poll(listener) times out");
  double dt = now() - t0;
  CHECK(dt >= 0.12 && dt < 0.5, "poll timeout is about 150 ms");

  int c = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
  int r = connect(c, (struct sockaddr *)&a, sizeof a);
  CHECK(r == 0 || (r < 0 && errno == EINPROGRESS), "non-blocking connect");
  struct pollfd pc = {c, POLLOUT, 0};
  CHECK(poll(&pc, 1, 3000) == 1 && (pc.revents & POLLOUT), "poll POLLOUT after connect");
  int err = -1;
  socklen_t el = sizeof err;
  CHECK(getsockopt(c, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0, "SO_ERROR is 0");
  pl.revents = 0;
  CHECK(poll(&pl, 1, 3000) == 1 && (pl.revents & POLLIN), "listener readable");
  struct sockaddr_in pa;
  socklen_t pal = sizeof pa;
  int s = accept(l, (struct sockaddr *)&pa, &pal);
  CHECK(s >= 0 && pa.sin_family == AF_INET && pa.sin_addr.s_addr == htonl(INADDR_LOOPBACK), "accept");

  /* data flows; POLLOUT is ready, POLLIN only after a write */
  struct pollfd ps = {s, POLLIN | POLLOUT, 0};
  CHECK(poll(&ps, 1, 1000) == 1 && ps.revents == POLLOUT, "only POLLOUT initially");
  CHECK(write(c, "ping", 4) == 4, "write ping");
  ps.revents = 0;
  CHECK(poll(&ps, 1, 3000) == 1 && (ps.revents & POLLIN), "POLLIN after write");
  char b[8];
  CHECK(read(s, b, sizeof b) == 4, "read ping");

  /* peer close: POLLIN with EOF, read returns 0 */
  close(c);
  ps.events = POLLIN;
  ps.revents = 0;
  CHECK(poll(&ps, 1, 3000) == 1 && (ps.revents & POLLIN), "POLLIN on peer close");
  CHECK(read(s, b, sizeof b) == 0, "EOF");
  close(s);
  close(l);

  /* refused connect: non-blocking, SO_ERROR reports it */
  int d = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
  r = connect(d, (struct sockaddr *)&a, sizeof a);
  CHECK(r < 0 && (errno == EINPROGRESS || errno == ECONNREFUSED), "connect to a closed port");
  if (r < 0 && errno == EINPROGRESS) {
    struct pollfd pd = {d, POLLOUT, 0};
    CHECK(poll(&pd, 1, 5000) == 1, "poll on failed connect");
    CHECK(pd.revents & (POLLERR | POLLHUP), "POLLERR|POLLHUP on failed connect");
    err = 0;
    el = sizeof err;
    CHECK(getsockopt(d, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == ECONNREFUSED, "SO_ERROR is ECONNREFUSED");
    el = sizeof err;
    CHECK(getsockopt(d, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0, "SO_ERROR is cleared");
  }
  close(d);

  /* UDP */
  int u1 = socket(AF_INET, SOCK_DGRAM, 0), u2 = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in ua;
  memset(&ua, 0, sizeof ua);
  ua.sin_family = AF_INET;
  ua.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  CHECK(bind(u1, (struct sockaddr *)&ua, sizeof ua) == 0, "udp bind");
  al = sizeof ua;
  getsockname(u1, (struct sockaddr *)&ua, &al);
  CHECK(sendto(u2, "datagram", 8, 0, (struct sockaddr *)&ua, sizeof ua) == 8, "sendto");
  struct sockaddr_in from;
  socklen_t fl = sizeof from;
  char db[4];
  ssize_t n = recvfrom(u1, db, sizeof db, 0, (struct sockaddr *)&from, &fl);
  CHECK(n == 4 && !memcmp(db, "data", 4), "recvfrom truncates to the buffer");
  CHECK(from.sin_family == AF_INET && from.sin_addr.s_addr == htonl(INADDR_LOOPBACK), "recvfrom source");
  struct timeval tv = {0, 50000};
  setsockopt(u1, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  CHECK(recv(u1, db, sizeof db, 0) < 0 && errno == EAGAIN, "UDP SO_RCVTIMEO");
  close(u1);
  close(u2);
  DONE();
}
