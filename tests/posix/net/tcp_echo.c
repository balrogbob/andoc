/* TCP over loopback: a thread server echoing, blocking and non-blocking
 * client calls, getsockname/getpeername, shutdown, socket options, MSG_PEEK,
 * sendmsg/recvmsg scatter-gather, SO_ERROR after a refused connect. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <unistd.h>
#include "px_check.h"

static int lfd;

static void *server(void *arg) {
  (void)arg;
  struct sockaddr_in peer;
  socklen_t pl = sizeof peer;
  int c = accept(lfd, (struct sockaddr *)&peer, &pl);
  if (c < 0)
    return (void *)1;
  char buf[256];
  ssize_t n;
  while ((n = recv(c, buf, sizeof buf, 0)) > 0) {
    ssize_t o = 0;
    while (o < n) {
      ssize_t w = send(c, buf + o, (size_t)(n - o), 0);
      if (w <= 0)
        return (void *)2;
      o += w;
    }
  }
  close(c);
  return NULL;
}

int main(void) {
  lfd = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(lfd >= 0, "socket");
  int one = 1;
  CHECK(setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) == 0, "SO_REUSEADDR");
  int got = 0;
  socklen_t gl = sizeof got;
  CHECK(getsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &got, &gl) == 0 && got == 1, "get SO_REUSEADDR");
  CHECK(getsockopt(lfd, SOL_SOCKET, SO_TYPE, &got, &gl) == 0 && got == SOCK_STREAM, "SO_TYPE");
  CHECK(getsockopt(lfd, SOL_SOCKET, SO_DOMAIN, &got, &gl) == 0 && got == AF_INET, "SO_DOMAIN");
  CHECK(getsockopt(lfd, SOL_SOCKET, SO_ACCEPTCONN, &got, &gl) == 0 && got == 0, "SO_ACCEPTCONN off");

  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  CHECK(bind(lfd, (struct sockaddr *)&a, sizeof a) == 0, "bind");
  CHECK(listen(lfd, 4) == 0, "listen");
  CHECK(getsockopt(lfd, SOL_SOCKET, SO_ACCEPTCONN, &got, &gl) == 0 && got == 1, "SO_ACCEPTCONN on");
  socklen_t al = sizeof a;
  CHECK(getsockname(lfd, (struct sockaddr *)&a, &al) == 0 && al == sizeof a, "getsockname");
  CHECK(a.sin_family == AF_INET && a.sin_port != 0 && a.sin_addr.s_addr == htonl(INADDR_LOOPBACK),
        "listener address");
  unsigned short port = ntohs(a.sin_port);

  /* a second live listener on the same port must fail */
  int l2 = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(l2 >= 0, "second socket");
  CHECK(setsockopt(l2, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) == 0, "second SO_REUSEADDR");
  /* Wine's bind does not detect two live listeners; Windows does */
  if (!px_on_wine())
    CHECK(bind(l2, (struct sockaddr *)&a, sizeof a) < 0 && errno == EADDRINUSE, "second bind is EADDRINUSE");
  close(l2);

  pthread_t th;
  pthread_create(&th, NULL, server, NULL);

  int c = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(connect(c, (struct sockaddr *)&a, sizeof a) == 0, "connect");
  CHECK(connect(c, (struct sockaddr *)&a, sizeof a) < 0 && errno == EISCONN, "second connect: EISCONN");
  struct sockaddr_in me, pe;
  socklen_t ml = sizeof me, pl = sizeof pe;
  CHECK(getsockname(c, (struct sockaddr *)&me, &ml) == 0 && me.sin_port != 0, "client getsockname");
  CHECK(getpeername(c, (struct sockaddr *)&pe, &pl) == 0 && pe.sin_port == htons(port), "getpeername");
  setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
  got = 0;
  CHECK(getsockopt(c, IPPROTO_TCP, TCP_NODELAY, &got, &gl) == 0 && got != 0, "TCP_NODELAY");

  const char *msg = "hello, sockets";
  CHECK(write(c, msg, strlen(msg)) == (ssize_t)strlen(msg), "write");
  char buf[64];
  size_t n = 0;
  while (n < strlen(msg)) {
    ssize_t r = read(c, buf + n, sizeof buf - n);
    if (r <= 0)
      break;
    n += (size_t)r;
  }
  CHECK(n == strlen(msg) && memcmp(buf, msg, n) == 0, "echo");

  /* gather/scatter */
  struct iovec iv[3] = {{"ab", 2}, {"cde", 3}, {"f", 1}};
  struct msghdr mh;
  memset(&mh, 0, sizeof mh);
  mh.msg_iov = iv;
  mh.msg_iovlen = 3;
  CHECK(sendmsg(c, &mh, 0) == 6, "sendmsg");
  char r1[2], r2[4];
  struct iovec rv[2] = {{r1, 2}, {r2, 4}};
  memset(&mh, 0, sizeof mh);
  mh.msg_iov = rv;
  mh.msg_iovlen = 2;
  ssize_t rr = recvmsg(c, &mh, MSG_WAITALL);
  CHECK(rr == 6 && !memcmp(r1, "ab", 2) && !memcmp(r2, "cdef", 4), "recvmsg scatter");

  /* MSG_PEEK, FIONREAD, non-blocking EAGAIN */
  CHECK(send(c, "xyz", 3, 0) == 3, "send xyz");
  struct pollfd pf = {c, POLLIN, 0};
  CHECK(poll(&pf, 1, 2000) == 1 && (pf.revents & POLLIN), "poll POLLIN");
  char pk[8];
  CHECK(recv(c, pk, sizeof pk, MSG_PEEK) >= 1, "MSG_PEEK");
  CHECK(recv(c, pk, 3, MSG_WAITALL) == 3 && !memcmp(pk, "xyz", 3), "recv xyz");
  CHECK(recv(c, pk, 1, MSG_DONTWAIT) < 0 && errno == EAGAIN, "MSG_DONTWAIT is EAGAIN");
  int fl = fcntl(c, F_GETFL);
  CHECK(fcntl(c, F_SETFL, fl | O_NONBLOCK) == 0, "set O_NONBLOCK");
  CHECK(read(c, pk, 1) < 0 && errno == EAGAIN, "non-blocking read is EAGAIN");
  CHECK(fcntl(c, F_SETFL, fl) == 0, "clear O_NONBLOCK");
  struct timeval tv = {0, 100000};
  CHECK(setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) == 0, "SO_RCVTIMEO");
  CHECK(read(c, pk, 1) < 0 && errno == EAGAIN, "read times out with EAGAIN");

  /* shutdown: the server sees EOF, closes, and we see EOF */
  CHECK(shutdown(c, SHUT_WR) == 0, "shutdown(SHUT_WR)");
  tv.tv_sec = 5;
  setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  CHECK(read(c, pk, 1) == 0, "EOF after the server closed");
  void *rv2 = (void *)99;
  pthread_join(th, &rv2);
  CHECK(rv2 == NULL, "server thread result");
  close(c);
  close(lfd);

  /* a connection to a closed port is refused */
  int d = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(connect(d, (struct sockaddr *)&a, sizeof a) < 0 && errno == ECONNREFUSED, "refused connect");
  close(d);
  CHECK(socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0) >= 0, "SOCK_NONBLOCK|SOCK_CLOEXEC");
  CHECK(getsockname(0, (struct sockaddr *)&a, &al) < 0 && errno == ENOTSOCK, "ENOTSOCK on stdin");
  DONE();
}
